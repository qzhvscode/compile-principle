/*
 * 程序名：app.js
 * 所属模块：在线工作台（C 负责）
 * 功能：工作台的主程序。
 *       1. 把源程序交给本地服务（web/server.py）编译，得到四元式（优化前、优化后）、
 *          优化备注和 P-code；点任意一行，把对应的源码行、四元式和 P-code 一起标亮；
 *       2. 用 vm.js 运行 P-code，支持单步、后退、执行到下一行、播放和拖动进度条，
 *          每一步交给 stack.js 画运行栈和活动记录链；
 *       3. 再让服务用 D 的虚拟机跑一遍，逐步核对 PC、B、T 和输出；
 *       （新建、打开、保存源程序在 file.js 里）
 *       4. 右边两个窗口：点标签把一个视图放进空窗口，两个都占着时换掉先打开的那个；
 *          再点一次已选中的标签（或窗口右上角的 ×）关掉它。左右两边中间的竖条可以拖。
 * 主要函数：compileAndRun  编译、运行、核对
 *           clickTab       点标签：打开视图，已经开着就关掉
 *           buildModel     整理 pl0 dump 的结果，算出四元式和源码行、P-code 的对应关系
 *           renderCode     画四元式、优化备注和 P-code
 *           linksFromLine / linksFromQuad / linksFromPcode  点一行时求出相关的行
 *           showStep       显示第 k 步
 * 作者：刘通良（C）    日期：2026-12-15
 */

var RECORD_LIMIT = 20000; // 最多记录多少步快照，和 server.py 的 TRACE_LIMIT 一样
var LINE_HEIGHT = 19; // 源程序每行的高度（像素），和 style.css 一致
var EDIT_PADDING = 6;

// 四元式运算符的写法，下标就是 include/pl0/quad.hpp 里 QOp 的编号
var QOP_NAMES = ["+", "-", "*", "/", "mod", "neg", "odd", ":=", "j", "j=", "j<>", "j<", "j<=", "j>",
  "j>=", "jz", "label", "param", "call", "ret", "enter", "read", "write", "nop", "retval",
  "loadidx", "storeidx", "addr", "loadind", "storeind"];

var OPR_NAMES = ["返回", "取负", "+", "-", "*", "/", "odd", "mod", "=", "<>", "<", ">=", ">", "<="];

// 示例分组的中文名
var GROUP_NAMES = {
  "贯穿例": "贯穿例", classic: "经典算法", opt: "优化", runtime: "运行时语义",
  "runtime/backend": "运行时（D 补充）", m0: "M0 样例", m1: "M1", m3: "M3", m4: "M4", m6: "M6",
  cminus: "C−", errors: "出错与警告", grammar: "文法覆盖"
};

// 右边两个窗口里能放的视图，id 对应 index.html 里的 view-xxx
var VIEWS = [
  { id: "orig", title: "四元式（优化前）" },
  { id: "opt", title: "四元式（优化后）" },
  { id: "remarks", title: "优化备注" },
  { id: "pcode", title: "P-code" },
  { id: "stack", title: "运行栈" },
  { id: "frames", title: "活动记录" }
];

var app = {
  examples: [],
  slots: [null, null], // 两个窗口里放的视图 id，null 表示空着
  openedAt: [0, 0], // 每个窗口是第几次打开的，都占着时换掉数小的那个
  openCount: 0,
  exampleValue: "", // 示例下拉框现在选的是哪一项，"" 表示自己的程序
  model: null, // 编译结果整理后的数据
  run: null, // vm.js 的运行结果
  current: 0, // 正在看第几步
  timer: null, // 自动播放的定时器
  dirty: false, // 源程序改过、还没重新编译
  compiling: false, // 编译请求发出去了、结果还没回来
  links: null, // 当前标亮的相关行
  execLine: 0, // 正在执行的源码行
  errorLines: {}, // 有编译错误的行
  execRows: [], // 当前标成“正在执行”的行，换步时清掉
  request: 0 // 请求编号，旧请求的结果回来时丢掉
};

function byId(id) {
  return document.getElementById(id);
}

function setStatus(text, bad) {
  var box = byId("status");
  box.textContent = text;
  box.className = bad ? "status bad" : "status";
}

function postJson(url, body) {
  return fetch(url, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(body)
  }).then(function (response) {
    return response.json();
  });
}

// ---------------- 示例 ----------------

function loadExamples() {
  fetch("/api/examples").then(function (response) {
    return response.json();
  }).then(function (data) {
    app.examples = data.examples;
    var select = byId("example");
    var blank = document.createElement("option"); // 自己的程序：下拉框显示空白
    blank.value = "";
    blank.hidden = true;
    select.appendChild(blank);
    var groups = {};
    for (var k = 0; k < app.examples.length; k++) {
      var ex = app.examples[k];
      if (!groups[ex.group]) {
        groups[ex.group] = document.createElement("optgroup");
        groups[ex.group].label = GROUP_NAMES[ex.group] || ex.group;
        select.appendChild(groups[ex.group]);
      }
      var option = document.createElement("option");
      option.value = String(k);
      option.textContent = ex.name + "：" + ex.title;
      groups[ex.group].appendChild(option);
    }
    if (app.examples.length) chooseExample(0);
  }).catch(function () {
    setStatus("连不上本地服务。请在仓库根目录运行 python web/server.py，再打开它给出的网址。", true);
  });
}

function chooseExample(k) {
  var ex = app.examples[k];
  byId("example").value = String(k);
  app.exampleValue = String(k);
  putSource(ex.source);
  byId("lang").value = ex.lang;
  byId("level").value = String(ex.level);
  byId("input").value = ex.input.replace(/\s+/g, " ");
  setFile(ex.name + extOfLang(ex.lang), null, ex.source, false); // 示例没改过就不算“未保存”
  compileAndRun();
}

// ---------------- 编译 ----------------

function currentRequest() {
  return {
    source: byId("source").value,
    lang: byId("lang").value,
    level: Number(byId("level").value),
    input: byId("input").value
  };
}

function compileAndRun() {
  stopPlay();
  closeDisabledViews();
  var body = currentRequest();
  app.request++;
  var mine = app.request;
  setStatus("编译中……");
  app.compiling = true;
  postJson("/api/compile", body).then(function (res) {
    if (mine !== app.request) return; // 又点了一次编译，这个结果作废
    app.compiling = false;
    if (res.error) { // 请求本身不对（比如源程序太长）：上一次的结果也清掉，免得看着像是这次的
      app.model = null;
      app.run = null;
      showDiagnostics([], [], "");
      clearPanels();
      renderBackdrop();
      setStatus(res.error, true);
      return;
    }
    showDiagnostics(res.diagnostics || [], res.ok ? [] : res.messages || [], body.source);
    // 编译途中又改了源程序的话，结果对应的是发请求时的源程序，还算“改过、没编译”
    app.dirty = byId("source").value !== body.source;
    app.links = null;
    if (!res.ok) {
      app.model = null;
      app.run = null;
      clearPanels();
      setStatus("编译出错", true);
      renderBackdrop();
      return;
    }
    app.model = buildModel(res);
    renderCode();
    startRun(body, mine);
    if (app.dirty) setStatus("已修改，Ctrl+Enter 重新编译");
  }).catch(function (e) {
    if (mine !== app.request) return;
    app.compiling = false;
    setStatus("连不上本地服务：" + e.message, true);
  });
}

// 用 vm.js 从头运行，再请服务用 D 的虚拟机核对
function startRun(body, mine) {
  var model = app.model;
  app.run = null; // 先放掉上一次的快照，再跑新的
  app.run = runProgram(model.pcode, body.input, RECORD_LIMIT, true);
  var slider = byId("slider");
  slider.max = String(app.run.snapshots.length - 1);
  showStep(0);
  var text = "编译成功";
  if (app.run.truncated) text += "，只回放前 " + (app.run.snapshots.length - 1) + " 步"; // 步数多或者栈很深时只记前面一段
  setStatus(text, false);

  var check = byId("check");
  check.className = "check";
  check.textContent = "";
  check.title = "";
  postJson("/api/trace", body).then(function (trace) {
    if (mine !== app.request) return;
    if (trace.error) {
      check.className = "check bad";
      check.textContent = "核对失败：" + trace.error;
      return;
    }
    var result = compareWithTrace(app.run, trace);
    if (result.ok) {
      check.className = "check ok";
      check.textContent = "✔ 与 D 的虚拟机一致";
      check.title = result.message; // 鼠标停上去看比对了多少步
    } else {
      check.className = "check bad";
      check.textContent = "✘ 与 D 的虚拟机不一致：" + result.message;
    }
  }).catch(function (e) {
    check.className = "check bad";
    check.textContent = "核对失败：" + e.message;
  });
}

// 只改了输入：不用重新编译，重新运行一遍
function rerun() {
  if (app.compiling) { // 编译结果还没回来，旧的模型不能用：带着新输入重新编译
    compileAndRun();
    return;
  }
  if (!app.model || app.dirty) return;
  stopPlay();
  app.request++;
  startRun(currentRequest(), app.request);
}

// source 是这次编译的源程序，pl0 给的位置按 UTF-8 字节算，要换算成 JS 下标（见 text.js）
function showDiagnostics(list, messages, source) {
  var box = byId("diagnostics");
  box.innerHTML = "";
  app.errorLines = {};
  // 没有带位置的诊断时（比如命令行参数不对），把 pl0 的原话列出来
  if (!list.length) {
    for (var m = 0; m < messages.length; m++) {
      var line = document.createElement("div");
      line.className = "error";
      line.textContent = messages[m];
      box.appendChild(line);
    }
  }
  for (var k = 0; k < list.length; k++) {
    var d = list[k];
    var begin = d.range ? d.range.begin : { line: 0, col: 0, offset: 0 };
    var end = d.range ? d.range.end : begin;
    var from = byteOffsetToIndex(source, begin.offset);
    var to = byteOffsetToIndex(source, end.offset);
    if (to <= from) to = from + 1;
    var div = document.createElement("div");
    div.className = d.severity === "error" ? "error" : "warning";
    div.textContent = "第 " + begin.line + " 行第 " + columnOf(source, from) + " 列　E" + d.code + "　" + d.message;
    div.setAttribute("data-from", String(from));
    div.setAttribute("data-to", String(to));
    div.onclick = function () {
      var src = byId("source");
      src.focus();
      src.setSelectionRange(Number(this.getAttribute("data-from")), Number(this.getAttribute("data-to")));
    };
    box.appendChild(div);
    if (d.severity === "error" && begin.line > 0) app.errorLines[begin.line] = true;
  }
}

function clearPanels() {
  var ids = ["orig", "opt", "remarks", "pcode", "registers", "output", "frames", "check", "stack"];
  for (var k = 0; k < ids.length; k++) byId(ids[k]).innerHTML = "";
  var svg = byId("links");
  while (svg.firstChild) svg.removeChild(svg.firstChild);
  byId("slider").max = "0";
}

// ---------------- 整理编译结果 ----------------

// 把 pl0 dump 里按过程分开的四元式接成一个数组。P-code 的 quad 字段就是这个数组的下标
function flattenQuads(funcs) {
  var list = { funcs: [], quads: [] };
  for (var k = 0; k < funcs.length; k++) {
    var fn = funcs[k];
    list.funcs.push({ proc: fn.proc, level: fn.level, start: list.quads.length, count: fn.code.length });
    for (var j = 0; j < fn.code.length; j++) {
      var q = fn.code[j];
      list.quads.push({
        g: list.quads.length, proc: fn.proc, index: q.index, op: q.op,
        a1: q.a1, a2: q.a2, res: q.res, prov: q.prov, line: 0
      });
    }
  }
  return list;
}

// 溯源编号 → 源码行（取区间开头那一行），没有溯源信息时返回 0
function provLine(model, id) {
  var p = model.prov[id];
  if (p && p.range && p.range.begin.line > 0) return p.range.begin.line;
  return 0;
}

// 从地址 pc 往后找第一条带四元式编号的指令，看它属于哪个过程
function procOfPc(model, pc) {
  for (var k = pc; k < model.pcode.length; k++) {
    var g = model.pcode[k].quad;
    if (g >= 0 && g < model.active.quads.length) return model.active.quads[g].proc;
  }
  return undefined;
}

function buildModel(res) {
  var d = res.dump;
  var model = {
    lang: res.lang, level: res.level, symbols: {}, prov: {}, hasProv: false,
    pcode: d.pcode, remarks: res.remarks || [], stats: res.stats,
    entryProc: {}, mainProc: 0, slotNames: {}, tempNames: {},
    rows: { orig: [], opt: [], pcode: [] }
  };
  var k, j, q;
  for (k = 0; k < d.symtab.length; k++) model.symbols[d.symtab[k].id] = d.symtab[k];
  if (d.prov) {
    model.hasProv = true;
    for (k = 0; k < d.prov.length; k++) model.prov[d.prov[k].id] = d.prov[k];
  }
  model.orig = flattenQuads(d.quad);
  model.opt = flattenQuads(d.opt_quad || d.quad);
  // -O0 时 P-code 由优化前的四元式生成，-O1/-O2 时由优化后的生成
  model.active = model.level > 0 ? model.opt : model.orig;
  model.other = model.level > 0 ? model.orig : model.opt;

  // 四元式对应的源码行：先看溯源信息；C− 没有溯源视图，就看由它生成的 P-code 在哪一行
  var pcodeLine = {};
  for (k = 0; k < model.pcode.length; k++) {
    var ins = model.pcode[k];
    if (ins.quad >= 0 && ins.line > 0 && !pcodeLine[ins.quad]) pcodeLine[ins.quad] = ins.line;
  }
  var lineByProv = {};
  for (k = 0; k < model.active.quads.length; k++) {
    q = model.active.quads[k];
    q.line = provLine(model, q.prov) || pcodeLine[q.g] || 0;
    if (q.line && q.prov > 0) lineByProv[q.prov] = q.line;
  }
  for (k = 0; k < model.other.quads.length; k++) {
    q = model.other.quads[k];
    q.line = provLine(model, q.prov) || lineByProv[q.prov] || 0;
  }

  // 过程入口：0 号指令 JMP 到主程序，CAL 的目标是各个过程
  var entries = [];
  if (model.pcode.length && model.pcode[0].op === "JMP") entries.push(model.pcode[0].a);
  for (k = 0; k < model.pcode.length; k++) {
    if (model.pcode[k].op === "CAL") entries.push(model.pcode[k].a);
  }
  for (k = 0; k < entries.length; k++) {
    var proc = procOfPc(model, entries[k]);
    if (proc !== undefined) model.entryProc[entries[k]] = proc;
  }
  if (entries.length && model.entryProc[entries[0]] !== undefined) model.mainProc = model.entryProc[entries[0]];
  else if (model.active.funcs.length) model.mainProc = model.active.funcs[0].proc;

  // 每个过程活动记录里各偏移放的是哪个名字
  for (k = 0; k < d.symtab.length; k++) {
    var sym = d.symtab[k];
    if (sym.offset === null || sym.offset === undefined || sym.scope === null || sym.scope === undefined) continue;
    if (!model.slotNames[sym.scope]) model.slotNames[sym.scope] = {};
    var names = model.slotNames[sym.scope];
    if (sym.kind === "Var") names[sym.offset] = sym.name;
    else if (sym.kind === "Param") names[sym.offset] = sym.name;
    else if (sym.kind === "RefParam") names[sym.offset] = sym.name + "（引用）"; // 单元里存的是地址
    else if (sym.kind === "Array" && sym.array && sym.array.dimensions.length) {
      var dim = sym.array.dimensions[0];
      for (j = 0; j <= dim.upper - dim.lower; j++) names[sym.offset + j] = sym.name + "[" + (dim.lower + j) + "]";
    }
  }
  // 临时量放在帧里哪个偏移：看 STO 指令对应的四元式结果是不是临时量
  for (k = 0; k < model.pcode.length; k++) {
    var st = model.pcode[k];
    if (st.op !== "STO" || st.l !== 0 || st.quad < 0 || st.quad >= model.active.quads.length) continue;
    q = model.active.quads[st.quad];
    if (!q.res || q.res.kind !== "Temp") continue;
    if (!model.tempNames[q.proc]) model.tempNames[q.proc] = {};
    var temps = model.tempNames[q.proc];
    var tname = "t" + q.res.value;
    if (temps[st.a] === undefined) temps[st.a] = tname;
    else if (temps[st.a].split("/").indexOf(tname) < 0) temps[st.a] += "/" + tname;
  }
  return model;
}

// ---------------- 画代码栏 ----------------

function operandText(model, o) {
  if (!o || o.kind === "None") return "-";
  if (o.kind === "Const") return String(o.value);
  if (o.kind === "Sym") {
    var sym = model.symbols[o.value];
    return sym ? sym.name : "?" + o.value;
  }
  if (o.kind === "Temp") return "t" + o.value;
  if (o.kind === "Label") return "L" + o.value;
  return String(o.value); // QuadIndex：同一过程里的四元式下标
}

function quadText(model, q) {
  var name = QOP_NAMES[q.op] !== undefined ? QOP_NAMES[q.op] : "op" + q.op;
  return "(" + name + ", " + operandText(model, q.a1) + ", " + operandText(model, q.a2) + ", " +
    operandText(model, q.res) + ")";
}

function makeRow(html, title) {
  var div = document.createElement("div");
  div.className = "row";
  div.innerHTML = html;
  if (title) div.title = title;
  return div;
}

function makeHead(text) {
  var div = document.createElement("div");
  div.className = "fhead";
  div.textContent = text;
  return div;
}

function renderQuadList(model, which) {
  var box = byId(which);
  var list = model[which];
  box.innerHTML = "";
  model.rows[which] = [];
  for (var k = 0; k < list.funcs.length; k++) {
    var fn = list.funcs[k];
    box.appendChild(makeHead(frameTitle(model, fn.proc)));
    for (var j = fn.start; j < fn.start + fn.count; j++) {
      var q = list.quads[j];
      var row = makeRow('<span class="idx">' + q.index + "</span>" + escapeText(quadText(model, q)));
      row.setAttribute("data-g", String(q.g));
      row.onclick = makeQuadClick(which, q.g);
      box.appendChild(row);
      model.rows[which][q.g] = row;
    }
  }
}

function makeQuadClick(which, g) {
  return function () {
    applyLinks(linksFromQuad(app.model, which, g), true);
  };
}

function makePcodeClick(k) {
  return function () {
    applyLinks(linksFromPcode(app.model, k), true);
  };
}

function makeRemarkClick(r) {
  return function () {
    applyLinks(linksFromRemark(app.model, r), true);
  };
}

// P-code 每条指令的作用，鼠标停在行上时显示
function instrHelp(ins) {
  var op = ins.op;
  if (op === "LIT") return "把常数 " + ins.a + " 压栈";
  if (op === "LOD") return "把层差 " + ins.l + "、偏移 " + ins.a + " 的变量值压栈";
  if (op === "STO") return "栈顶存进层差 " + ins.l + "、偏移 " + ins.a + " 的变量，退栈";
  if (op === "CAL") return "调用入口在 " + ins.a + " 的过程：栈顶上方建 SL、DL、RA，B 指向新记录";
  if (op === "INT") return ins.a >= 0 ? "T 加 " + ins.a + "，开辟空间" : "T 减 " + (-ins.a) + "，退回空间（值还留在内存里）";
  if (op === "JMP") return "无条件跳到 " + ins.a;
  if (op === "JPC") return "栈顶为 0（条件假）时跳到 " + ins.a + "，退栈";
  if (op === "RED") return "读一个整数，存进层差 " + ins.l + "、偏移 " + ins.a + " 的变量";
  if (op === "WRT") return "输出栈顶，退栈";
  if (op === "LDA") return "把层差 " + ins.l + "、偏移 " + ins.a + " 的变量地址压栈";
  if (op === "LDI") return "栈顶是地址，换成这个地址里的值";
  if (op === "STI") return "栈顶的值存进次栈顶给的地址，退两格";
  if (op === "BND") return "检查栈顶下标在 [" + ins.l + ", " + ins.a + "] 里";
  if (op === "OPR") {
    if (ins.a === 0) return "过程返回：T = B-1，P = RA，B = DL";
    if (ins.a === 1) return "栈顶取负";
    if (ins.a === 6) return "栈顶是奇数得 1，否则得 0";
    return "次栈顶 " + (OPR_NAMES[ins.a] || "?") + " 栈顶，结果留在次栈顶";
  }
  return "";
}

function instrText(ins) {
  return ins.op + " " + ins.l + ", " + ins.a;
}

function renderPcode(model) {
  var box = byId("pcode");
  box.innerHTML = "";
  model.rows.pcode = [];
  for (var k = 0; k < model.pcode.length; k++) {
    var ins = model.pcode[k];
    if (model.entryProc[k] !== undefined) box.appendChild(makeHead(frameTitle(model, model.entryProc[k])));
    var note = "";
    if (ins.op === "OPR" && ins.a !== 0) note = OPR_NAMES[ins.a] || "";
    var html = '<span class="idx">' + k + '</span><span class="op">' + ins.op + "</span> " + ins.l + ", " + ins.a +
      (note ? '<span class="note">' + escapeText(note) + "</span>" : "");
    var row = makeRow(html, instrHelp(ins));
    row.onclick = makePcodeClick(k);
    box.appendChild(row);
    model.rows.pcode[k] = row;
  }
}

function renderRemarks(model) {
  var box = byId("remarks");
  box.innerHTML = "";
  if (model.level === 0) return;
  for (var k = 0; k < model.remarks.length; k++) {
    var r = model.remarks[k];
    var tag = '<span class="tag' + (r.kind === "missed" ? " missed" : "") + '">' + escapeText(r.pass) + "</span>";
    var row = makeRow(tag + escapeText(r.message));
    row.onclick = makeRemarkClick(r);
    box.appendChild(row);
  }
}

function renderCode() {
  var model = app.model;
  renderQuadList(model, "orig");
  if (model.level > 0) {
    renderQuadList(model, "opt");
  } else { // -O0 不优化，“优化后”的标签点不了
    byId("opt").innerHTML = "";
    model.rows.opt = [];
  }
  renderRemarks(model);
  renderPcode(model);
  renderBackdrop();
}

// ---------------- 联动标亮 ----------------

function emptyLinks() {
  return { lines: {}, orig: {}, opt: {}, pcode: {} };
}

// 同一个溯源编号的四元式：优化前后对得上的那几条
function addQuadFamily(model, links, prov) {
  if (!(prov > 0)) return;
  var lists = ["orig", "opt"];
  for (var w = 0; w < 2; w++) {
    var quads = model[lists[w]].quads;
    for (var k = 0; k < quads.length; k++) {
      if (quads[k].prov === prov) {
        links[lists[w]][k] = true;
        if (quads[k].line) links.lines[quads[k].line] = true;
      }
    }
  }
}

// 由已标出的四元式找出它们生成的 P-code
function addPcodeOfQuads(model, links) {
  var marked = model.level > 0 ? links.opt : links.orig;
  for (var k = 0; k < model.pcode.length; k++) {
    if (marked[model.pcode[k].quad]) links.pcode[k] = true;
  }
}

function linksFromLine(model, line) {
  var links = emptyLinks();
  links.lines[line] = true;
  var lists = ["orig", "opt"];
  for (var w = 0; w < 2; w++) {
    var quads = model[lists[w]].quads;
    for (var k = 0; k < quads.length; k++) {
      if (quads[k].line === line) links[lists[w]][k] = true;
    }
  }
  for (var j = 0; j < model.pcode.length; j++) {
    if (model.pcode[j].line === line) links.pcode[j] = true;
  }
  return links;
}

function linksFromQuad(model, which, g) {
  var links = emptyLinks();
  var q = model[which].quads[g];
  links[which][g] = true;
  if (q.line) links.lines[q.line] = true;
  addQuadFamily(model, links, q.prov);
  addPcodeOfQuads(model, links);
  return links;
}

function linksFromPcode(model, k) {
  var links = emptyLinks();
  var ins = model.pcode[k];
  links.pcode[k] = true;
  if (ins.line > 0) links.lines[ins.line] = true;
  var q = model.active.quads[ins.quad];
  if (q) {
    links[model.level > 0 ? "opt" : "orig"][q.g] = true;
    addQuadFamily(model, links, q.prov);
  }
  return links;
}

function linksFromRemark(model, r) {
  var links = emptyLinks();
  var line = provLine(model, r.prov);
  if (line) links.lines[line] = true;
  addQuadFamily(model, links, r.prov);
  addPcodeOfQuads(model, links);
  return links;
}

// 让列表滚到能看见这一行（只滚列表自己，不滚整个页面）
function scrollRowIntoView(box, row) {
  if (!box.clientHeight) return; // 这个视图没放在窗口里
  var top = row.offsetTop;
  if (top < box.scrollTop + 24 || top > box.scrollTop + box.clientHeight - 24) {
    box.scrollTop = top - box.clientHeight / 3;
  }
}

function scrollSourceToLine(line) {
  var src = byId("source");
  var top = (line - 1) * LINE_HEIGHT + EDIT_PADDING;
  if (top < src.scrollTop || top > src.scrollTop + src.clientHeight - 2 * LINE_HEIGHT) {
    src.scrollTop = top - src.clientHeight / 3;
  }
  syncScroll();
}

function applyLinks(links, scroll) {
  var model = app.model;
  if (!model) return;
  app.links = links;
  var names = ["orig", "opt", "pcode"];
  for (var w = 0; w < 3; w++) {
    var rows = model.rows[names[w]];
    var first = null;
    for (var k = 0; k < rows.length; k++) {
      if (!rows[k]) continue;
      if (links[names[w]][k]) {
        rows[k].classList.add("linked");
        if (!first) first = rows[k];
      } else {
        rows[k].classList.remove("linked");
      }
    }
    if (scroll && first) scrollRowIntoView(byId(names[w]), first);
  }
  if (scroll) {
    for (var line in links.lines) {
      scrollSourceToLine(Number(line));
      break;
    }
  }
  renderBackdrop();
}

// 标出正在执行的 P-code、四元式和源码行
function applyExec(snap) {
  var model = app.model;
  for (var k = 0; k < app.execRows.length; k++) app.execRows[k].classList.remove("exec", "exec-soft");
  app.execRows = [];
  app.execLine = 0;
  if (snap.p >= 0 && snap.p < model.pcode.length) {
    var ins = model.pcode[snap.p];
    var row = model.rows.pcode[snap.p];
    row.classList.add("exec");
    app.execRows.push(row);
    scrollRowIntoView(byId("pcode"), row);
    var q = model.active.quads[ins.quad];
    var activeName = model.level > 0 ? "opt" : "orig";
    if (q && model.rows[activeName][q.g]) {
      var qrow = model.rows[activeName][q.g];
      qrow.classList.add("exec");
      app.execRows.push(qrow);
      scrollRowIntoView(byId(activeName), qrow);
    }
    if (q && model.level > 0 && q.prov > 0) { // 优化前对应的四元式加一道竖线
      for (var j = 0; j < model.orig.quads.length; j++) {
        if (model.orig.quads[j].prov === q.prov && model.rows.orig[j]) {
          model.rows.orig[j].classList.add("exec-soft");
          app.execRows.push(model.rows.orig[j]);
        }
      }
    }
    app.execLine = ins.line;
    if (ins.line > 0) scrollSourceToLine(ins.line);
  }
  renderBackdrop();
}

// ---------------- 源程序编辑区 ----------------

function renderGutter() {
  var count = byId("source").value.split("\n").length;
  var gutter = byId("gutter");
  if (gutter.childNodes.length === count + 1) return; // 行数没变（最后还有一个垫高用的空行）
  var html = [];
  for (var k = 1; k <= count; k++) html.push('<div data-line="' + k + '">' + k + "</div>");
  html.push('<div style="height:40px"></div>');
  gutter.innerHTML = html.join("");
}

function renderBackdrop() {
  var count = byId("source").value.split("\n").length;
  var html = [];
  for (var k = 1; k <= count; k++) {
    var cls = [];
    if (app.links && app.links.lines[k]) cls.push("linked");
    if (app.execLine === k) cls.push("exec");
    if (app.errorLines[k]) cls.push("error");
    html.push('<div class="' + cls.join(" ") + '"></div>');
  }
  html.push('<div style="height:40px"></div>'); // 文本框有横向滚动条时多出来的高度
  byId("backdrop").innerHTML = html.join("");
  renderGutter();
  syncScroll();
}

function syncScroll() {
  var src = byId("source");
  byId("backdrop").scrollTop = src.scrollTop;
  byId("gutter").scrollTop = src.scrollTop;
}

// 光标所在的行
function caretLine() {
  var src = byId("source");
  return src.value.substring(0, src.selectionStart).split("\n").length;
}

function onSourceClick() {
  if (!app.model || app.dirty) return;
  applyLinks(linksFromLine(app.model, caretLine()), true);
}

function onSourceInput() {
  app.dirty = true;
  app.links = null;
  app.execLine = 0;
  app.errorLines = {};
  renderBackdrop();
  setStatus("已修改，Ctrl+Enter 重新编译");
}

// ---------------- 运行控制 ----------------

// P、B、T、步数，以及指令寄存器 I（刚执行的那条指令）
function renderRegisters(snap) {
  var items = [["P", snap.p], ["B", snap.b], ["T", snap.t], ["步数", snap.step]];
  var html = "";
  for (var k = 0; k < items.length; k++) html += "<div>" + items[k][0] + " = <b>" + items[k][1] + "</b></div>";
  var ins = "-";
  if (snap.i >= 0 && snap.i < app.model.pcode.length) ins = snap.i + "　" + instrText(app.model.pcode[snap.i]);
  html += '<div class="wide">I = <b>' + escapeText(ins) + "</b></div>";
  byId("registers").innerHTML = html;
}

function renderOutput(snap, k) {
  var run = app.run;
  var last = k === run.snapshots.length - 1;
  var count = last ? run.output.length : snap.outputCount;
  var html = "";
  for (var j = 0; j < count; j++) html += escapeText(String(run.output[j])) + " ";
  if (last && run.error) html += '<span class="err">' + escapeText(run.error) + "</span>";
  byId("output").innerHTML = html;
}

function showStep(k) {
  var run = app.run;
  if (!run || !app.model) return;
  if (k < 0) k = 0;
  if (k > run.snapshots.length - 1) k = run.snapshots.length - 1;
  app.current = k;
  var snap = run.snapshots[k];
  byId("slider").value = String(k);
  renderRegisters(snap);
  renderOutput(snap, k);
  // 运行栈和活动记录只在放进窗口时才画（画箭头要用到行的位置）
  if (isOpen("stack")) {
    var table = byId("stack");
    var rows = renderStack(app.model, snap, table, byId("links"));
    var topRow = rows[snap.t] || rows[snap.b];
    if (topRow) { // 滚到能看见栈顶
      var box = byId("stack-scroll");
      var y = table.offsetTop + topRow.offsetTop;
      if (y < box.scrollTop + 20 || y > box.scrollTop + box.clientHeight - 30) box.scrollTop = y - box.clientHeight / 3;
    }
  }
  if (isOpen("frames")) renderFrames(app.model, snap, byId("frames"));
  applyExec(snap);
  byId("btn-back").disabled = k === 0;
  byId("btn-reset").disabled = k === 0;
  byId("btn-step").disabled = k === run.snapshots.length - 1;
  byId("btn-line").disabled = k === run.snapshots.length - 1;
  byId("btn-end").disabled = k === run.snapshots.length - 1;
}

function lineOfSnap(snap) {
  if (snap.p < 0 || snap.p >= app.model.pcode.length) return 0;
  return app.model.pcode[snap.p].line;
}

// 一直执行到下一条指令换到别的源码行
function stepLine() {
  var run = app.run;
  if (!run) return;
  var start = lineOfSnap(run.snapshots[app.current]);
  var k = app.current + 1;
  while (k < run.snapshots.length - 1) {
    var line = lineOfSnap(run.snapshots[k]);
    if (line > 0 && line !== start) break;
    k++;
  }
  showStep(k);
}

function stopPlay() {
  if (app.timer) {
    clearInterval(app.timer);
    app.timer = null;
  }
  byId("btn-play").textContent = "播放";
}

function togglePlay() {
  if (!app.run) return;
  if (app.timer) {
    stopPlay();
    return;
  }
  if (app.current >= app.run.snapshots.length - 1) showStep(0);
  byId("btn-play").textContent = "暂停";
  app.timer = setInterval(function () {
    if (app.current >= app.run.snapshots.length - 1) stopPlay();
    else showStep(app.current + 1);
  }, Number(byId("speed").value));
}

// ---------------- 右边两个窗口 ----------------

function isOpen(id) {
  return app.slots[0] === id || app.slots[1] === id;
}

// -O0 不优化，“优化后”和“优化备注”点不了
function viewDisabled(id) {
  return (id === "opt" || id === "remarks") && byId("level").value === "0";
}

function makeTabClick(id) {
  return function () {
    clickTab(id);
  };
}

function buildTabs() {
  var box = byId("tabs");
  for (var k = 0; k < VIEWS.length; k++) {
    var tab = document.createElement("button");
    tab.className = "tab";
    tab.id = "tab-" + VIEWS[k].id;
    tab.textContent = VIEWS[k].title;
    tab.onclick = makeTabClick(VIEWS[k].id);
    box.appendChild(tab);
  }
}

function renderTabs() {
  for (var k = 0; k < VIEWS.length; k++) {
    var tab = byId("tab-" + VIEWS[k].id);
    tab.className = isOpen(VIEWS[k].id) ? "tab on" : "tab";
    tab.disabled = viewDisabled(VIEWS[k].id);
  }
}

function viewTitle(id) {
  for (var k = 0; k < VIEWS.length; k++) {
    if (VIEWS[k].id === id) return VIEWS[k].title;
  }
  return "";
}

// 把视图 id 放进第 k 个窗口；id 为 null 表示清空这个窗口
function putView(k, id) {
  var slot = byId("slot" + k);
  if (app.slots[k] !== null) byId("store").appendChild(byId("view-" + app.slots[k])); // 原来的视图收起来
  app.slots[k] = id;
  if (id === null) {
    slot.className = "panel slot empty";
    slot.querySelector(".slot-title").textContent = "";
  } else {
    slot.querySelector(".slot-body").appendChild(byId("view-" + id));
    slot.className = "panel slot";
    slot.querySelector(".slot-title").textContent = viewTitle(id);
    app.openCount++;
    app.openedAt[k] = app.openCount;
  }
  renderTabs();
  if (app.model && app.run) showStep(app.current); // 刚放进窗口的视图按当前这一步重画、滚到正在执行的行
}

// 点标签：已经开着就关掉；否则有空窗口放进空窗口，两个都占着就换掉先打开的那个
function clickTab(id) {
  if (viewDisabled(id)) return;
  if (app.slots[0] === id) {
    putView(0, null);
    return;
  }
  if (app.slots[1] === id) {
    putView(1, null);
    return;
  }
  var k;
  if (app.slots[0] === null) k = 0;
  else if (app.slots[1] === null) k = 1;
  else if (app.openedAt[0] < app.openedAt[1]) k = 0;
  else k = 1;
  putView(k, id);
}

// 换成 -O0 时，关掉放着“优化后”“优化备注”的窗口
function closeDisabledViews() {
  for (var k = 0; k < 2; k++) {
    if (app.slots[k] !== null && viewDisabled(app.slots[k])) putView(k, null);
  }
  renderTabs();
}

// ---------------- 拖动左右两边中间的竖条 ----------------

var drag = { on: false };

function startDrag(e) {
  drag.on = true;
  document.body.classList.add("dragging");
  e.preventDefault();
}

function moveDrag(e) {
  if (!drag.on) return;
  var layout = byId("layout");
  var box = layout.getBoundingClientRect();
  var left = e.clientX - box.left - 8; // 8 是 layout 左边的内边距
  var max = box.width - 400; // 右边至少留 400 像素
  if (left > max) left = max;
  if (left < 300) left = 300;
  layout.style.gridTemplateColumns = left + "px 8px 1fr";
}

function endDrag() {
  if (!drag.on) return;
  drag.on = false;
  document.body.classList.remove("dragging");
  if (app.model && app.run && isOpen("stack")) showStep(app.current); // 宽度变了，箭头重画一遍
}

function onKey(e) {
  if (byId("dialog").open) return; // 对话框开着时按键归对话框
  var tag = e.target.tagName;
  if (e.ctrlKey && e.key === "Enter") {
    e.preventDefault();
    compileAndRun();
    return;
  }
  if (tag === "TEXTAREA" || tag === "INPUT" || tag === "SELECT") return;
  if (!app.run) return;
  if (e.key === "ArrowRight") showStep(app.current + 1);
  else if (e.key === "ArrowLeft") showStep(app.current - 1);
  else if (e.key === "ArrowDown") stepLine();
  else if (e.key === "Home") showStep(0);
  else if (e.key === "End") showStep(app.run.snapshots.length - 1);
  else if (e.key === " ") togglePlay();
  else return;
  e.preventDefault();
}

function init() {
  var src = byId("source");
  src.addEventListener("scroll", syncScroll);
  src.addEventListener("click", onSourceClick);
  src.addEventListener("keyup", function (e) {
    if (e.key.indexOf("Arrow") === 0 || e.key === "Home" || e.key === "End") onSourceClick();
  });
  src.addEventListener("input", onSourceInput);
  byId("gutter").addEventListener("click", function (e) {
    var line = Number(e.target.getAttribute("data-line"));
    if (line && app.model && !app.dirty) applyLinks(linksFromLine(app.model, line), true);
  });
  byId("compile").onclick = compileAndRun;
  byId("example").onchange = function () {
    var k = this.value;
    this.value = app.exampleValue; // 先退回原来那项，确定要换了再换
    guardUnsaved(function () { chooseExample(Number(k)); });
  };
  byId("level").onchange = compileAndRun;
  byId("lang").onchange = function () {
    if (file.untitled) setFile("未命名" + extOfLang(this.value), null, file.saved, true);
    compileAndRun();
  };
  byId("input").onchange = rerun;
  byId("btn-reset").onclick = function () { stopPlay(); showStep(0); };
  byId("btn-back").onclick = function () { stopPlay(); showStep(app.current - 1); };
  byId("btn-step").onclick = function () { stopPlay(); showStep(app.current + 1); };
  byId("btn-line").onclick = function () { stopPlay(); stepLine(); };
  byId("btn-end").onclick = function () { stopPlay(); showStep(app.run ? app.run.snapshots.length - 1 : 0); };
  byId("btn-play").onclick = togglePlay;
  byId("slider").oninput = function () { stopPlay(); showStep(Number(this.value)); };
  byId("speed").onchange = function () {
    if (app.timer) { stopPlay(); togglePlay(); }
  };
  byId("slot0").querySelector(".close").onclick = function () { putView(0, null); };
  byId("slot1").querySelector(".close").onclick = function () { putView(1, null); };
  byId("splitter").addEventListener("mousedown", startDrag);
  document.addEventListener("mousemove", moveDrag);
  document.addEventListener("mouseup", endDrag);
  initFile();
  buildTabs();
  putView(0, null);
  putView(1, null);
  document.addEventListener("keydown", onKey);
  renderBackdrop();
  loadExamples();
}

window.addEventListener("load", init);
