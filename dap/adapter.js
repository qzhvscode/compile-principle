'use strict';

const path = require('node:path');
const {Session} = require('./session');
let serial = 0, buffer = Buffer.alloc(0), session, state, program, source;
let firstStop = true, running = false, pause = false, outputCount = 0;
let breaks = [], watches = [];
// 回退后 VM 会清空最近写入列表，保留每步写过的地址供反向观察点查询。
const writesByStep = new Map();
function send(msg) {
  const body = Buffer.from(JSON.stringify({seq: ++serial, ...msg}));
  process.stdout.write('Content-Length: ' + body.length + '\r\n\r\n');
  process.stdout.write(body);
}
function event(name, body) { send({type:'event', event:name, body}); }
function respond(req, body, error) {
  send({type:'response', command:req.command, request_seq:req.seq, success:!error, body, message:error});
}
function lineAt(s) {
  const instruction=s.code[s.pc];
  // 入口 INT 先建立活动记录，执行后形参才可见；条件断点从第一条源码指令生效。
  if (!instruction || (instruction.op === 'INT' && instruction.quad === -1)) return 0;
  return instruction.line || 0;
}
function depth(s) { return s.frames.length; }
function stopped(reason, description) {
  running = false;
  event('stopped', {reason, description, threadId:1, allThreadsStopped:true});
}
async function read(command) {
  state = await session.request(command);
  if (command === 'step' && !state.error) writesByStep.set(state.step,state.writes || []);
  if (command.startsWith('set ') && !state.error)
    for (const step of writesByStep.keys()) if (step > state.step) writesByStep.delete(step);
  for (const value of state.output.slice(outputCount)) {
    event('output', {category:'stdout', output:String(value) + '\n'});
  }
  outputCount = state.output.length;
  return state;
}
function local(name, frame = state.frames[0]) {
  // 按静态链找名字；递归调用者的同名局部量不在当前作用域中。
  while (frame) {
    const found = frame.vars.find(v => v.name === name);
    if (found) return found;
    if (frame.level === 0 || frame.sl === frame.base) break;
    frame = state.frames.find(f => f.base === frame.sl);
  }
}
function condition(text) {
  if (!text) return () => true;
  const m = /^\s*([A-Za-z_]\w*)\s*(==|!=|>=|<=|>|<)\s*(-?\d+)\s*$/.exec(text);
  if (!m) throw Error('条件格式例如 k == 2 或 r >= 1');
  const [,name,op,number] = m;
  const n = Number(number);
  return () => {
    const v = local(name)?.value;
    if (v === undefined) return false;
    switch (op) {
      case '==': return v === n;
      case '!=': return v !== n;
      case '>': return v > n;
      case '<': return v < n;
      case '>=': return v >= n;
      case '<=': return v <= n;
    }
  };
}
function hitLine(prev) {
  const ln = lineAt(state);
  // 同一行的一组 P-code 只停一次；循环回跳到同一行仍须重新命中。
  const entered = ln !== lineAt(prev) || depth(prev) !== depth(state) || state.pc <= prev.pc;
  return entered && breaks.some(b => b.line === ln && b.test());
}
function watchHit(s) {
  const writes = writesByStep.get(s.step) || [];
  return watches.some(address => writes.includes(address));
}
async function move(kind, instruction) {
  running = true;
  pause = false;
  const start = state;
  const reverse = kind === 'stepBack' || kind === 'reverseContinue';
  try {
    while (!pause) {
      if ((reverse && !state.step) || (!reverse && state.halted))
        return stopped(reverse ? 'entry' : 'step', reverse ? '程序入口' : '程序已结束，可继续后退');
      const prev = state;
      await read(reverse ? 'back' : 'step');
      if (state.error) return stopped('exception', state.error);
      if (watchHit(reverse ? prev : state)) return stopped('data breakpoint');
      if (reverse ? (lineAt(state) !== lineAt(prev) || state.pc >= prev.pc || depth(state) !== depth(prev))
                    && breaks.some(b => b.line === lineAt(state) && b.test()) : hitLine(prev))
        return stopped('breakpoint');
      if (state.halted && !reverse) return stopped('step', '程序已结束，可继续后退');
      if (kind === 'continue' || kind === 'reverseContinue') continue;
      if (kind === 'stepOut' && depth(state) >= depth(start) && state.step > 0) continue;
      if (kind === 'next' && depth(state) > depth(start)) continue;
      if (instruction || lineAt(state) !== lineAt(start) || depth(state) !== depth(start) || state.step === 0)
        return stopped('step');
    }
    stopped('pause');
  } catch (err) { stopped('exception', err.message); }
}

async function handle(req) {
  const a = req.arguments || {};
  switch (req.command) {
    case 'initialize':
      return respond(req, {supportsConfigurationDoneRequest:true, supportsStepBack:true,
        supportsConditionalBreakpoints:true, supportsDataBreakpoints:true,
        supportsSetVariable:true, supportsSteppingGranularity:true, supportsExceptionInfoRequest:true});
    case 'launch': {
      program = path.resolve(a.program);
      source = path.resolve(a.source || a.program);
      session = new Session(a.pl0 || 'pl0', program, a.input || [], a.nonlocal, a.cwd);
      await read('state');
      if (state.error) throw Error(state.error);
      firstStop = a.stopOnEntry !== false;
      respond(req, {});
      return event('initialized', {});
    }
    case 'setBreakpoints': {
      // Windows 下 VS Code 与启动配置的盘符、目录大小写可能不同。
      const applies = a.source?.path && path.relative(source, a.source.path) === '';
      breaks = applies ? [] : breaks;
      const validLines = new Set(state.code.map(i => i.line));
      const result = (a.breakpoints || []).map(bp => {
        try {
          if (!applies || !validLines.has(bp.line)) throw Error('此行没有对应的目标指令');
          breaks.push({line:bp.line, test:condition(bp.condition)});
          return {verified:true,line:bp.line};
        } catch (err) { return {verified:false, line:bp.line, message:err.message}; }
      });
      return respond(req, {breakpoints:result});
    }
    case 'configurationDone':
      respond(req, {});
      if (firstStop) return stopped('entry');
      if (breaks.some(b => b.line === lineAt(state) && b.test())) return stopped('breakpoint');
      return void move('continue');
    case 'threads': return respond(req,{threads:[{id:1,name:'PL/0 VM'}]});
    case 'stackTrace': {
      // 外层暂停在调用子过程的 CAL 指令；RA 指向 CAL 之后。
      const frames = state.frames.map((f,id) => {
        const pc = id === 0 ? state.pc : state.frames[id - 1].ra - 1;
        return {id:id+1,name:f.name + '  B=' + f.base + ' SL=' + f.sl + ' DL=' + f.dl,
          source:{name:path.basename(source),path:source},line:Math.max(1,state.code[pc]?.line || 1),column:1};
      });
      const start = a.startFrame || 0;
      return respond(req,{stackFrames:frames.slice(start, a.levels ? start+a.levels : undefined),totalFrames:frames.length});
    }
    case 'scopes':
      return respond(req, {scopes:[{name:'活动记录',variablesReference:a.frameId,expensive:false}]});
    case 'variables': {
      const f = state.frames[a.variablesReference - 1];
      const variables = (f?.vars || []).map(v => ({name:v.name,value:String(v.value),type:'int32',variablesReference:0}));
      return respond(req,{variables});
    }
    case 'dataBreakpointInfo': {
      const v = state.frames[a.variablesReference - 1]?.vars.find(v => v.name === a.name);
      return respond(req,{dataId:v ? String(v.address) : null,description:v ? '观察 STACK['+v.address+'] 写入' : '不可观察',
        accessTypes:['write'],canPersist:false});
    }
    case 'setDataBreakpoints':
      watches = (a.breakpoints || []).filter(b => /^\d+$/.test(b.dataId)).map(b => Number(b.dataId));
      return respond(req,{breakpoints:(a.breakpoints || []).map(b => ({verified:/^\d+$/.test(b.dataId)}))});
    case 'setVariable': {
      const v = state.frames[a.variablesReference - 1]?.vars.find(v => v.name === a.name);
      const number = Number(a.value);
      if (!v || !/^[+-]?\d+$/.test(a.value) || number < -2147483648 || number > 2147483647)
        throw Error('需要活动记录中的变量和 int32 整数');
      await read('set '+v.address+' '+number);
      if (state.error) throw Error(state.error);
      return respond(req,{value:String(number),variablesReference:0});
    }
    case 'evaluate': {
      const v = local(a.expression?.trim(),state.frames[(a.frameId || 1)-1]);
      if (!v) throw Error('此处没有该变量');
      return respond(req,{result:String(v.value),variablesReference:0});
    }
    case 'exceptionInfo':
      return respond(req,{exceptionId:'VM',description:state.error || '虚拟机错误',breakMode:'always'});
    case 'next': case 'stepIn': case 'stepOut': case 'continue': case 'stepBack': case 'reverseContinue':
      if (running) throw Error('程序正在运行');
      respond(req,{allThreadsContinued:true});
      event('continued',{threadId:1,allThreadsContinued:true});
      return void move(req.command, a.granularity === 'instruction');
    case 'pause': pause = true; return respond(req,{});
    case 'disconnect':
      pause = true; session?.close(); respond(req,{}); event('terminated',{}); return;
    default: return respond(req,{},'未支持的调试请求 '+req.command);
  }
}

let sequence = Promise.resolve();
process.stdin.on('data', data => {
  buffer = Buffer.concat([buffer,data]);
  for (;;) {
    const end = buffer.indexOf('\r\n\r\n');
    if (end < 0) break;
    const match = /^Content-Length:\s*(\d+)\s*$/im.exec(buffer.subarray(0,end).toString());
    if (!match) { process.exitCode = 1; process.stdin.destroy(); break; }
    const finish = end+4+Number(match[1]);
    if (buffer.length < finish) break;
    const req = JSON.parse(buffer.subarray(end+4,finish));
    buffer = buffer.subarray(finish);
    sequence = sequence.then(() => handle(req)).catch(err => respond(req,{},err.message));
  }
});
process.stdin.on('end', () => { pause = true; session?.close(); });
