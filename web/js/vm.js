/*
 * 程序名：vm.js
 * 所属模块：在线工作台（C 负责）
 * 功能：在浏览器里解释执行 P-code。每执行一步就把寄存器和整个运行栈记下来，
 *       工作台的单步、后退、拖动进度条和运行栈图都用这些记录，不用再问服务器。
 * 对应课件：第 8 章 PL/0 解释程序 interpret（P、B、T、I 四个寄存器，SL、DL、RA 三个连接单元）
 * 说明：每条指令的做法照 D 的 src/vm/vm.cpp 写，包括 32 位回绕、除数为零、层差越界等检查，
 *       报错文字也和 D 一样（E5000 PC=… line=… 原因），这样页面能拿 pl0 trace 的输出逐步核对。
 *       没有照搬的只有 D 调试器的“回退”和“改值”，这里直接存每一步的快照。
 * 主要函数：runProgram       从头运行一个程序，返回每一步的快照和最终结果
 *           step             执行一条指令
 *           compareWithTrace 和 D 的虚拟机逐步比较 PC、B、T，再比较输出和总步数
 * 作者：刘通良（C）    日期：2026-12-15
 */

var VM_MAX_STEPS = 1000000; // 和 D 的默认限额相同
var VM_MAX_STACK = 65536;
var VM_MAX_INPUTS = 100000;
// 快照里最多存这么多个单元（栈单元，加上每个活动记录按 4 个算）。每步都复制整个栈，
// 死递归时 2 万步能存到 2 亿个单元、4 GB 内存，所以除了步数再限制一下总量
var VM_MAX_RECORD_CELLS = 4000000;

// 把输入框里的文字切成一个个整数串，空格、逗号、换行都算分隔
function splitInput(text) {
  var parts = String(text || "").split(/[\s,]+/);
  var tokens = [];
  for (var k = 0; k < parts.length; k++) {
    if (parts[k] !== "") tokens.push(parts[k]);
  }
  return tokens;
}

// 新建一台机器。主程序的活动记录已经放好：SL=0、DL=0、RA=-1，T 还是 -1
function newMachine(code, inputText) {
  return {
    code: code,
    p: 0, b: 0, t: -1, i: -1, // 下一条指令、基址、栈顶、刚执行的那条指令
    steps: 0, calls: 0, peak: 0,
    stack: [0, 0, -1],
    frames: [{ base: 0, level: 0, entry: -1, size: 0 }], // 活动记录链，最后一个是当前过程
    output: [],
    inputs: splitInput(inputText),
    consumed: 0,
    writes: [], // 这一步改写了哪些栈单元
    accessed: -1 // 这一步按名字访问的变量地址，没有为 -1
  };
}

// 出错：报错文字和 D 的虚拟机一样
function fail(m, msg) {
  var line = 0;
  if (m.p >= 0 && m.p < m.code.length) line = m.code[m.p].line;
  throw new Error("E5000 PC=" + m.p + " line=" + line + " " + msg);
}

function topFrame(m) {
  return m.frames[m.frames.length - 1];
}

function cell(m, addr) {
  if (addr < 0 || addr >= m.stack.length) fail(m, "栈地址越界");
  return m.stack[addr];
}

function checkTarget(m, pc) {
  if (pc < 0 || pc >= m.code.length) fail(m, "跳转地址越界");
}

// 沿静态链往外走 levels 层，得到那一层活动记录的基址（教材的 base 函数）
function baseOf(m, levels) {
  if (levels < 0 || levels > topFrame(m).level) fail(m, "层差越界");
  var addr = m.b;
  while (levels > 0) {
    addr = cell(m, addr);
    levels--;
  }
  return addr;
}

// 层差 levels、偏移 offset 的变量的绝对地址。偏移 -1 是函数返回值槽（C− 扩展）
function variable(m, levels, offset) {
  var frame = baseOf(m, levels);
  var addr = frame + offset;
  if ((offset < 3 && offset !== -1) || addr < 0 || addr > m.t) fail(m, "变量地址越界");
  return addr;
}

// 表达式栈上至少要有 count 个数，不能吃到本过程的变量区
function need(m, count) {
  if (m.t - count < m.b + topFrame(m).size - 1) fail(m, "表达式栈下溢");
}

function setTop(m, next) {
  if (next < m.b - 1 || next < -1) fail(m, "栈下溢");
  if (next >= VM_MAX_STACK) fail(m, "栈溢出");
  m.t = next;
  while (m.stack.length < next + 1) m.stack.push(0);
  if (m.t + 1 > m.peak) m.peak = m.t + 1;
}

function put(m, addr, value) {
  if (addr < 0 || addr >= VM_MAX_STACK) fail(m, "栈溢出");
  while (m.stack.length < addr + 1) m.stack.push(0);
  m.writes.push(addr);
  m.stack[addr] = value;
}

function push(m, value) {
  setTop(m, m.t + 1);
  put(m, m.t, value);
}

// 读一个 32 位有符号整数。允许前面带一个加号，和 D 的规则一样
function readInt(m) {
  if (m.consumed >= VM_MAX_INPUTS) fail(m, "输入个数超限");
  if (m.consumed >= m.inputs.length) fail(m, "输入耗尽");
  var body = m.inputs[m.consumed];
  if (body.charAt(0) === "+") {
    body = body.substring(1);
    if (body === "" || body.charAt(0) === "-") fail(m, "需要 32 位有符号整数");
  }
  if (!/^-?[0-9]+$/.test(body)) fail(m, "需要 32 位有符号整数");
  var value = Number(body);
  if (value > 2147483647 || value < -2147483648) fail(m, "需要 32 位有符号整数");
  m.consumed++;
  return value;
}

// 二元运算。结果都取低 32 位，除法向零截断（和 C++ 一样）
function binary(op, x, y) {
  if (op === 2) return (x + y) | 0;
  if (op === 3) return (x - y) | 0;
  if (op === 4) return Math.imul(x, y);
  if (op === 5) return Math.trunc(x / y) | 0;
  if (op === 7) return (x % y) | 0;
  if (op === 8) return x === y ? 1 : 0;
  if (op === 9) return x !== y ? 1 : 0;
  if (op === 10) return x < y ? 1 : 0;
  if (op === 11) return x >= y ? 1 : 0;
  if (op === 12) return x > y ? 1 : 0;
  return x <= y ? 1 : 0; // 13
}

// 执行一条指令。出错时抛出异常，机器停在出错前的样子由调用方处理
function step(m) {
  m.writes = [];
  m.accessed = -1;
  if (m.p === -1) return;
  checkTarget(m, m.p);
  if (m.steps >= VM_MAX_STEPS) fail(m, "执行步数超限");
  var s = m.code[m.p];
  var next = m.p + 1;
  var f = topFrame(m);
  var addr, x, y;

  if (s.op === "BND") { // 数组下标检查（C− 扩展）：栈顶要在 [l, a] 里
    need(m, 1);
    if (m.stack[m.t] < s.l || m.stack[m.t] > s.a) fail(m, "数组下标越界");
  } else if (s.op === "LIT") {
    push(m, s.a);
  } else if (s.op === "INT") {
    var newTop = m.t + s.a;
    if (f.size && newTop < m.b + f.size - 1) fail(m, "INT 退栈越过活动记录");
    if (!f.size && m.t === m.b - 1 && s.a >= 3) f.size = s.a; // 过程入口的 INT 定下帧大小
    setTop(m, newTop);
  } else if (s.op === "LOD" || s.op === "LDA" || s.op === "RED" || s.op === "STO") {
    addr = variable(m, s.l, s.a);
    m.accessed = addr;
    if (s.op === "LOD") {
      push(m, cell(m, addr));
    } else if (s.op === "LDA") {
      push(m, addr);
    } else if (s.op === "RED") {
      put(m, addr, readInt(m));
    } else {
      need(m, 1);
      put(m, addr, m.stack[m.t]);
      m.t--;
    }
  } else if (s.op === "LDI" || s.op === "STI") { // 按地址间接读写（C− 扩展）
    var count = s.op === "LDI" ? 1 : 2;
    need(m, count);
    addr = m.stack[m.t - count + 1];
    if (addr < 0 || addr > m.t - count) fail(m, "间接地址越界");
    m.accessed = addr;
    if (s.op === "LDI") {
      put(m, m.t, m.stack[addr]);
    } else {
      put(m, addr, m.stack[m.t]);
      m.t -= 2;
    }
  } else if (s.op === "JMP" || s.op === "JPC") {
    checkTarget(m, s.a);
    if (s.op === "JMP") {
      next = s.a;
    } else {
      need(m, 1);
      x = m.stack[m.t];
      m.t--;
      if (x === 0) next = s.a;
    }
  } else if (s.op === "WRT") {
    need(m, 1);
    m.output.push(m.stack[m.t]);
    m.t--;
  } else if (s.op === "CAL") {
    // 新活动记录从栈顶上面开始：SL 静态链、DL 动态链、RA 返回地址
    checkTarget(m, s.a);
    var sl = baseOf(m, s.l);
    var level = f.level - s.l + 1;
    if (m.t + 3 >= VM_MAX_STACK) fail(m, "栈溢出");
    var nb = m.t + 1;
    put(m, nb, sl);
    put(m, nb + 1, m.b);
    put(m, nb + 2, next);
    m.frames.push({ base: nb, level: level, entry: s.a, size: 0 });
    m.b = nb;
    next = s.a;
    m.calls++;
  } else if (s.op === "OPR") {
    if (s.a === 0) { // 过程返回：T 退到 B-1，P 取 RA，B 取 DL
      var ra = cell(m, m.b + 2);
      var dl = cell(m, m.b + 1);
      if (m.frames.length === 1) {
        if (ra !== -1) fail(m, "主程序返回地址损坏");
      } else {
        checkTarget(m, ra);
        if (dl !== m.frames[m.frames.length - 2].base) fail(m, "动态链损坏");
        m.frames.pop();
      }
      next = ra;
      m.t = m.b - 1;
      m.b = dl;
    } else if (s.a === 1 || s.a === 6) { // 取负、odd
      need(m, 1);
      x = m.stack[m.t];
      if (s.a === 1) put(m, m.t, (-x) | 0);
      else put(m, m.t, x % 2 !== 0 ? 1 : 0);
    } else {
      if (s.a < 2 || s.a > 13) fail(m, "未知 OPR 子码");
      need(m, 2);
      x = m.stack[m.t - 1];
      y = m.stack[m.t];
      if ((s.a === 5 || s.a === 7) && y === 0) fail(m, "除数为零");
      m.t--;
      put(m, m.t, binary(s.a, x, y));
    }
  } else {
    fail(m, "未知指令 " + s.op);
  }
  m.i = m.p;
  m.p = next;
  m.steps++;
}

// 记下机器现在的样子。withStack 为 false 时只记寄存器（核对脚本用，省内存）
function snapshotOf(m, withStack) {
  var frames = [];
  for (var k = 0; k < m.frames.length; k++) {
    var f = m.frames[k];
    frames.push({ base: f.base, level: f.level, entry: f.entry, size: f.size });
  }
  var snap = {
    step: m.steps, p: m.p, i: m.i, b: m.b, t: m.t, calls: m.calls,
    outputCount: m.output.length, consumed: m.consumed,
    writes: m.writes.slice(), accessed: m.accessed, frames: frames
  };
  if (withStack) snap.stack = m.stack.slice();
  return snap;
}

// 一份快照占多少个单元，用来限制快照总量
function snapshotSize(snap) {
  var size = snap.frames.length * 4 + snap.writes.length;
  if (snap.stack) size += snap.stack.length;
  return size;
}

/*
 * 从头运行一个程序。
 * 输入：code 是 pl0 dump 给的 P-code 数组（每条有 op、l、a、line、quad）；
 *       inputText 是输入框里的文字；recordLimit 是最多记录多少步的快照；
 *       withStack 为 true 时快照里带整个运行栈。
 * 输出：{ snapshots, output, steps, error, halted, truncated, peak, calls }。
 *       snapshots[k] 是执行完 k 步以后（也就是第 k+1 步执行前）的样子；
 *       超过 recordLimit 步、或者快照总量超过 VM_MAX_RECORD_CELLS 以后不再记快照（truncated 为 true），
 *       但会接着运行到结束，好拿到输出和总步数。
 */
function runProgram(code, inputText, recordLimit, withStack) {
  var m = newMachine(code, inputText);
  var first = snapshotOf(m, withStack);
  var result = {
    snapshots: [first], output: m.output, steps: 0, error: "",
    halted: false, truncated: false, peak: 0, calls: 0
  };
  var recorded = snapshotSize(first); // 已经存了多少个单元
  var recording = true;
  while (m.p !== -1) {
    try {
      step(m);
    } catch (e) {
      result.error = e.message; // 出错的那一步不记快照，页面停在出错前
      break;
    }
    if (recording && result.snapshots.length > recordLimit) recording = false;
    if (recording) {
      var snap = snapshotOf(m, withStack);
      recorded += snapshotSize(snap);
      if (recorded > VM_MAX_RECORD_CELLS) recording = false; // 这一份不要了，后面也不再记
      else result.snapshots.push(snap);
    }
    if (!recording) result.truncated = true;
  }
  result.steps = m.steps;
  result.halted = m.p === -1;
  result.peak = m.peak;
  result.calls = m.calls;
  return result;
}

/*
 * 和 D 的虚拟机核对。trace 是服务返回的 { records, final }：
 * records[k] 是 pl0 trace 打印的第 k 步执行前的 [PC, B, T]，final 是 pl0 run --json 的结果。
 * 返回 { ok, checked, message }，message 是给人看的一句话。
 */
function compareWithTrace(result, trace) {
  var records = trace.records;
  var n = Math.min(records.length, result.snapshots.length);
  for (var k = 0; k < n; k++) {
    var s = result.snapshots[k];
    var r = records[k];
    if (s.p !== r[0] || s.b !== r[1] || s.t !== r[2]) {
      return {
        ok: false, checked: k,
        message: "第 " + k + " 步不一致：这里 P=" + s.p + " B=" + s.b + " T=" + s.t +
          "，D 的虚拟机 P=" + r[0] + " B=" + r[1] + " T=" + r[2]
      };
    }
  }
  var fin = trace.final || {};
  var theirOutput = fin.output || [];
  if (theirOutput.join(",") !== result.output.join(",")) {
    return { ok: false, checked: n, message: "输出不一致：这里 " + result.output.join(" ") + "，D 的虚拟机 " + theirOutput.join(" ") };
  }
  var theirError = fin.error || "";
  if (theirError !== result.error) {
    return { ok: false, checked: n, message: "出错信息不一致：这里“" + result.error + "”，D 的虚拟机“" + theirError + "”" };
  }
  if (!theirError && fin.steps !== result.steps) {
    return { ok: false, checked: n, message: "总步数不一致：这里 " + result.steps + "，D 的虚拟机 " + fin.steps };
  }
  var text = "比对了 " + n + " 个执行状态，P、B、T 都相同，输出相同";
  if (!theirError) text += "，总步数都是 " + result.steps;
  else text += "，都报“" + theirError + "”";
  return { ok: true, checked: n, message: text };
}

// 在 Node 里（核对脚本）也能用
if (typeof module !== "undefined") {
  module.exports = {
    runProgram: runProgram, compareWithTrace: compareWithTrace, splitInput: splitInput,
    snapshotSize: snapshotSize, MAX_RECORD_CELLS: VM_MAX_RECORD_CELLS
  };
}
