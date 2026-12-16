/*
 * 程序名：stack.js
 * 所属模块：在线工作台（C 负责）
 * 功能：把 vm.js 记下的某一步快照画出来：
 *       1. 运行栈：每个单元一行，高地址在上，按活动记录分组，标出 B、T，
 *          说明每个单元是 SL、DL、RA、哪个变量、临时量还是表达式栈；
 *          右边用箭头画出每个活动记录的静态链（实线）和动态链（虚线）；
 *       2. 活动记录链：从当前过程往下列出每个活动记录，写出动态链和静态链经过的过程。
 * 对应课件：第 8 章 运行时存储组织（活动记录、静态链、动态链、display）
 * 主要函数：frameTitle    过程编号 → 显示用的名字
 *           describeFrames 给快照里每个活动记录配上过程名
 *           cellLabel      说明某个栈单元是什么
 *           renderStack    画运行栈和箭头
 *           renderFrames   画活动记录链
 * 作者：刘通良（C）    日期：2026-12-15
 */

var SVG_NS = "http://www.w3.org/2000/svg";
var STACK_ROW_LIMIT = 400; // 活跃栈顶往下最多画这么多个单元，再加上主程序的活动记录
var GONE_ROW_LIMIT = 50; // 活跃栈顶以上已退栈单元最多画这么多个，多余部分合并为省略行
var FRAME_CARD_LIMIT = 40; // 活动记录最多画这么多张卡片（从当前过程往下数），再加上主程序
var CHAIN_NAME_LIMIT = 30; // 动态链最多写这么多个过程名

// 过程编号（符号表 id）→ 显示用的名字
function frameTitle(model, procId) {
  var sym = model.symbols[procId];
  if (!sym) return "过程 #" + procId;
  if (procId === model.mainProc) {
    if (model.lang === "cminus") return "全局区"; // C− 最底下一层放全局变量，再由它调用 main
    return "主程序 " + sym.name;
  }
  if (sym.kind === "Func") return "函数 " + sym.name;
  return "过程 " + sym.name;
}

// 活动记录链里用的短名字：只写过程名
function shortName(model, procId) {
  var sym = model.symbols[procId];
  if (!sym) return "?";
  if (procId === model.mainProc && model.lang === "cminus") return "全局区";
  return sym.name;
}

// 给快照里的每个活动记录配上过程编号、名字，以及它在栈上占到哪个地址
function describeFrames(model, snap) {
  var list = [];
  for (var k = 0; k < snap.frames.length; k++) {
    var f = snap.frames[k];
    var procId = k === 0 ? model.mainProc : model.entryProc[f.entry];
    if (procId === undefined) procId = -1;
    var sym = model.symbols[procId];
    list.push({
      index: k, base: f.base, level: f.level, size: f.size, entry: f.entry, procId: procId,
      name: frameTitle(model, procId), short: shortName(model, procId),
      isFunc: sym ? sym.kind === "Func" : false
    });
  }
  return list;
}

// 地址 addr 落在第几个活动记录里（各活动记录的基址从下往上是递增的）
function frameIndexOf(frames, addr) {
  var found = 0;
  for (var k = 0; k < frames.length; k++) {
    if (frames[k].base <= addr) found = k;
  }
  return found;
}

// 栈上还“活着”的最高地址：T 以下都算；刚 CAL 完、还没执行入口 INT 时，新记录的 SL、DL、RA 也算。
// 主程序返回以后（P = -1）整个栈都退掉了
function liveTop(frames, snap) {
  if (snap.p === -1) return -1;
  var top = snap.t;
  var last = frames[frames.length - 1];
  var linkTop = last.base + 2;
  if (last.size > 0) linkTop = last.base + last.size - 1;
  if (linkTop > top) top = linkTop;
  return top;
}

// 说明地址 addr 这个单元是什么。返回 { text, kind }，kind 用来上色
function cellLabel(model, frames, snap, addr) {
  if (addr > liveTop(frames, snap)) return { text: "", kind: "gone" };
  // 带返回值的函数，基址下面一格是返回值槽（C− 扩展）
  for (var j = 1; j < frames.length; j++) {
    if (frames[j].isFunc && frames[j].base - 1 === addr) {
      return { text: frames[j].short + " 的返回值", kind: "var" };
    }
  }
  var f = frames[frameIndexOf(frames, addr)];
  var off = addr - f.base;
  if (off === 0) return { text: "SL", kind: "link" };
  if (off === 1) return { text: "DL", kind: "link" };
  if (off === 2) return { text: "RA", kind: "link" };
  var names = model.slotNames[f.procId];
  if (names && names[off] !== undefined) return { text: names[off], kind: "var" };
  var temps = model.tempNames[f.procId];
  if (temps && temps[off] !== undefined) return { text: temps[off], kind: "var" };
  if (f.size > 0 && off < f.size) return { text: "", kind: "var" };
  return { text: "", kind: "expr" }; // 表达式栈
}

function addCell(tr, cls, text) {
  var td = document.createElement("td");
  td.className = cls;
  td.textContent = text;
  tr.appendChild(td);
  return td;
}

// 主程序活动记录的最高地址：有子过程时紧挨第 1 个子过程下面，只有主程序时按帧大小与栈顶计算
function mainFrameTop(frames, snap) {
  var maxAddr = Math.max(snap.stack.length - 1, snap.t);
  if (maxAddr < 0) return -1;
  if (frames.length > 1) return Math.min(frames[1].base - 1, maxAddr);
  var main = frames[0];
  var sizeTop = main.size > 0 ? main.base + main.size - 1 : main.base + 2;
  var top = sizeTop;
  if (snap.p !== -1 && snap.t > top) top = snap.t;
  return Math.min(top, maxAddr);
}

/*
 * 选择运行栈要画的地址和省略区间（高地址到低地址）：
 * - 以 anchor = Math.max(live, snap.t) 为基准；
 * - anchor 往下保留最多 STACK_ROW_LIMIT（400）个单元；
 * - anchor 以上已退栈单元最多保留 GONE_ROW_LIMIT（50）个，多余部分合并为「已退栈，省略地址 x–y」；
 * - 主程序活动记录 [0..mainTop] 始终完整保留。
 * 返回 { items, addrs, gaps }，renderStack 严格按 items 顺序渲染。
 */
function selectStackRows(snap, live, mainTop) {
  var top = snap.stack.length - 1;
  if (snap.t > top) top = snap.t;
  if (live > top) top = live;
  if (top < 0) return { items: [], addrs: [], gaps: [] };

  var safeMainTop = mainTop;
  if (safeMainTop < 0) safeMainTop = 0;
  if (safeMainTop > top) safeMainTop = top;

  var anchor = Math.max(live, snap.t);
  var low = anchor >= 0 ? Math.max(0, anchor - STACK_ROW_LIMIT + 1) : 0;
  var high = Math.min(top, Math.max(anchor, -1) + GONE_ROW_LIMIT);
  if (safeMainTop > high) high = safeMainTop;

  var items = [];
  var addrs = [];
  var gaps = [];

  if (high < top) {
    var upperGap = { kind: "gap", from: high + 1, to: top, gone: true };
    items.push(upperGap);
    gaps.push({ from: upperGap.from, to: upperGap.to, gone: true });
  }

  if (low <= safeMainTop + 1) {
    for (var a = high; a >= 0; a--) {
      items.push({ kind: "addr", addr: a });
      addrs.push(a);
    }
  } else {
    for (var b = high; b >= low; b--) {
      items.push({ kind: "addr", addr: b });
      addrs.push(b);
    }
    var midGap = { kind: "gap", from: safeMainTop + 1, to: low - 1, gone: false };
    items.push(midGap);
    gaps.push({ from: midGap.from, to: midGap.to, gone: false });
    for (var c = safeMainTop; c >= 0; c--) {
      items.push({ kind: "addr", addr: c });
      addrs.push(c);
    }
  }

  return { items: items, addrs: addrs, gaps: gaps };
}

/*
 * 画运行栈。table、svg 是页面里的元素，snap 是 vm.js 的一个快照。
 * 返回地址 → 表格行的对照表，画箭头用。
 */
function renderStack(model, snap, table, svg) {
  var frames = describeFrames(model, snap);
  var stack = snap.stack;
  var live = liveTop(frames, snap);
  var written = {};
  for (var w = 0; w < snap.writes.length; w++) written[snap.writes[w]] = true;

  table.innerHTML = "";
  var rows = {};
  var lastGroup = "";
  var mainTop = mainFrameTop(frames, snap);
  var selection = selectStackRows(snap, live, mainTop);
  for (var idx = 0; idx < selection.items.length; idx++) {
    var item = selection.items[idx];
    if (item.kind === "gap") {
      var gap = document.createElement("tr");
      gap.className = "gap";
      var gapText = item.gone
        ? "⋯　已退栈，省略地址 " + item.from + "–" + item.to
        : "⋯　地址 " + item.from + "–" + item.to;
      var gapCell = addCell(gap, "", gapText);
      gapCell.colSpan = 4;
      table.appendChild(gap);
      lastGroup = "gap";
      continue;
    }
    var addr = item.addr;
    var fi = frameIndexOf(frames, addr);
    var group = addr > live ? "gone" : "f" + fi;
    if (group !== lastGroup) { // 进入一个新的活动记录，先放一行标题
      var head = document.createElement("tr");
      head.className = "fhead";
      var title = "已退栈";
      if (group !== "gone") {
        var f = frames[fi];
        title = f.name + "　层 " + f.level;
        if (fi === frames.length - 1) head.className = "fhead current";
      }
      var td = addCell(head, "", title);
      td.colSpan = 4;
      table.appendChild(head);
      lastGroup = group;
    }
    var label = cellLabel(model, frames, snap, addr);
    var tr = document.createElement("tr");
    tr.className = "frame" + (fi % 4) + " " + label.kind;
    if (written[addr]) tr.className += " written";
    if (addr === snap.accessed) tr.className += " accessed";
    var ptr = "";
    if (addr === snap.b) ptr = "B→";
    if (addr === snap.t) ptr = ptr ? "B,T→" : "T→";
    addCell(tr, "ptr", ptr);
    addCell(tr, "addr", String(addr));
    addCell(tr, "val", addr < stack.length ? String(stack[addr]) : "");
    addCell(tr, "what", label.text);
    table.appendChild(tr);
    rows[addr] = tr;
  }
  drawLinks(svg, table, rows, frames, snap);
  return rows;
}

function svgElement(name, attrs) {
  var el = document.createElementNS(SVG_NS, name);
  for (var key in attrs) el.setAttribute(key, attrs[key]);
  return el;
}

// 行的竖直中线（相对表格顶端）
function rowMiddle(table, tr) {
  return table.offsetTop + tr.offsetTop + tr.offsetHeight / 2;
}

// 画静态链（实线）和动态链（虚线）。主程序的 SL、DL 指向自己，不画
function drawLinks(svg, table, rows, frames, snap) {
  while (svg.firstChild) svg.removeChild(svg.firstChild);
  var height = table.offsetTop + table.offsetHeight;
  svg.setAttribute("height", String(height));
  svg.style.height = height + "px";
  var defs = svgElement("defs", {});
  var kinds = ["sl", "dl"];
  var colors = ["#0969da", "#d1661c"];
  for (var c = 0; c < 2; c++) {
    var marker = svgElement("marker", {
      id: "arrow-" + kinds[c], viewBox: "0 0 8 8", refX: "7", refY: "4",
      markerWidth: "7", markerHeight: "7", orient: "auto"
    });
    marker.appendChild(svgElement("path", { d: "M0,0 L8,4 L0,8 z", fill: colors[c], stroke: "none" }));
    defs.appendChild(marker);
  }
  svg.appendChild(defs);

  // 先把所有箭头两头的位置都量出来，再一起画。边量边画的话，每画一条浏览器都要重新排版，递归深时很慢
  var lines = [];
  for (var k = 1; k < frames.length; k++) {
    var base = frames[k].base;
    for (var which = 0; which < 2; which++) {
      var from = rows[base + which];
      var target = rows[snap.stack[base + which]];
      if (!from || !target) continue;
      lines.push({ k: k, which: which, y1: rowMiddle(table, from), y2: rowMiddle(table, target) });
    }
  }
  for (var n = 0; n < lines.length; n++) {
    var line = lines[n];
    var kind = kinds[line.which];
    // 静态链弯得大一些，动态链小一些，免得两条线重在一起
    var bend = (line.which === 0 ? 46 : 24) + 14 * ((line.k - 1) % 5);
    var d = "M 4 " + line.y1 + " C " + bend + " " + line.y1 + ", " + bend + " " + line.y2 + ", 6 " + line.y2;
    svg.appendChild(svgElement("path", { d: d, "class": kind, "marker-end": "url(#arrow-" + kind + ")" }));
    var text = svgElement("text", { x: String(bend - 8), y: String((line.y1 + line.y2) / 2 + 4), "class": kind });
    text.textContent = line.which === 0 ? "SL" : "DL";
    svg.appendChild(text);
  }
}

// 从基址 base 找是第几个活动记录，找不到返回 -1
function frameAtBase(frames, base) {
  for (var k = 0; k < frames.length; k++) {
    if (frames[k].base === base) return k;
  }
  return -1;
}

// 画活动记录链：上面两行是当前过程的动态链和静态链，下面每个活动记录一张卡片
function renderFrames(model, snap, box) {
  var frames = describeFrames(model, snap);
  var stack = snap.stack;
  box.innerHTML = "";

  var chain = document.createElement("div");
  chain.className = "chain";
  var dyn = [];
  for (var k = frames.length - 1; k >= 0; k--) {
    if (frames.length > CHAIN_NAME_LIMIT && k === frames.length - CHAIN_NAME_LIMIT) { // 太长了，中间省掉
      dyn.push("⋯（共 " + frames.length + " 层）");
      k = 1;
      continue;
    }
    dyn.push(frames[k].short);
  }
  // 静态链：从当前记录沿 SL 往外走，走到主程序为止
  var stat = [];
  var at = frames.length - 1;
  var guard = 0;
  while (at >= 0 && guard < 1000) {
    stat.push(frames[at].short);
    if (at === 0) break;
    at = frameAtBase(frames, stack[frames[at].base]);
    guard++;
  }
  chain.innerHTML = '<div class="dl">动态链　' + escapeText(dyn.join(" → ")) + "</div>" +
    '<div class="sl">静态链　' + escapeText(stat.join(" → ")) + "</div>";
  box.appendChild(chain);

  for (var j = frames.length - 1; j >= 0; j--) {
    if (frames.length > FRAME_CARD_LIMIT + 1 && j === frames.length - FRAME_CARD_LIMIT - 1) {
      var more = document.createElement("div");
      more.className = "frame-more";
      more.textContent = "⋯　还有 " + (j) + " 个活动记录";
      box.appendChild(more);
      j = 1; // 跳到主程序（下一轮 j-- 以后是 0）
      continue;
    }
    var f = frames[j];
    var card = document.createElement("div");
    card.className = "frame-card" + (j === frames.length - 1 ? " current" : "");
    var html = '<div class="title">' + escapeText(f.name) + "</div>";
    html += '<div class="meta">层 ' + f.level + "　B=" + f.base;
    if (j > 0 && f.base + 2 < stack.length) {
      html += "　SL=" + stack[f.base] + "　DL=" + stack[f.base + 1] + "　RA=" + stack[f.base + 2];
    }
    html += "</div>";
    var names = model.slotNames[f.procId] || {};
    var vars = [];
    for (var off in names) {
      var addr = f.base + Number(off);
      if (addr <= snap.t && addr < stack.length) vars.push("<span>" + escapeText(names[off]) + " = " + stack[addr] + "</span>");
    }
    if (vars.length) html += '<div class="vars">' + vars.join("") + "</div>";
    card.innerHTML = html;
    box.appendChild(card);
  }
}

function escapeText(text) {
  return String(text).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
}

if (typeof module !== "undefined") {
  module.exports = {
    STACK_ROW_LIMIT: STACK_ROW_LIMIT,
    GONE_ROW_LIMIT: GONE_ROW_LIMIT,
    selectStackRows: selectStackRows,
    describeFrames: describeFrames,
    liveTop: liveTop,
    mainFrameTop: mainFrameTop,
    frameTitle: frameTitle,
    cellLabel: cellLabel,
    renderStack: renderStack,
    renderFrames: renderFrames
  };
}
