'use strict';
const fs = require('node:fs');
const path = require('node:path');
const {Session} = require('./session');

async function collect(args) {
  const program = path.resolve(args.program);
  const source = fs.readFileSync(args.source || program, 'utf8');
  const quadText = fs.readFileSync(args.ir || program, 'utf8');
  const session = new Session(args.pl0 || 'pl0', program,
    args.input ? args.input.split(',').map(Number) : [], args.nonlocal, undefined, args.opt === '2');
  try {
    let cur = await session.request('state');
    const {code} = cur, states = [];
    for (;;) {
      const {code:unused, ...step} = cur;
      states.push(step);
      if (cur.halted || cur.error || states.length >= 25000) break;
      cur = await session.request('step');
    }
    return {schema:1,name:path.basename(args.source || program),source,quadText,code,states};
  } finally { session.close(); }
}

if (require.main === module) {
  const args = {};
  for (let i=2;i<process.argv.length;i+=2) args[process.argv[i].slice(2)] = process.argv[i+1];
  if (!args.program || !args.out) {
    console.error('node dap/export-trace.js --pl0 build/debug/bin/pl0 --program examples/backend/factorial.ir --source examples/fact.pl0 --input 3 --out trace.json');
    process.exitCode = 2;
  } else collect(args).then(async data => {
    if (args.compare === 'yes') {
      const other = await collect({...args, opt:'2', compare:'no'});
      const metric = trace => {
        const last = trace.states.at(-1);
        let peak = 0;
        for (const s of trace.states) peak = Math.max(peak,s.t+1);
        return {instructions:trace.code.length, steps:last.step, peak, output:last.output, error:last.error, halted:last.halted};
      };
      data.comparison = {base:metric(data),optimized:metric(other)};
    }
    const result = JSON.stringify(data);
    fs.writeFileSync(args.out, args.out.endsWith('.js') ? 'window.PL0_TRACE = '+result+';\n' : result);
    const last = data.states.at(-1);
    console.log(data.name + ' · '+last.step+' 步 · '+(last.error || (last.halted ? '已结束' : '达到导出上限')));
  }).catch(e => { console.error(e.message); process.exitCode=1; });
}
module.exports = {collect};
