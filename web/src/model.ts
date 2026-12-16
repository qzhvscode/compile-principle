/**
 * 程序名：model.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：将编译器 dump JSON 整理为工作台统一模型 WorkbenchModel，提供三栏及跨阶段联动索引、
 *       安全 DOM 构造与文本格式化辅助函数。
 */

import { QOP_NAMES } from "./cfg";
import type {
  AnnotatedTreeData,
  AttributeGraphData,
  CompileResult,
  FlatQuadList,
  LinkSelection,
  OptRemark,
  PcodeInstr,
  QuadFunction,
  QuadOperand,
  SourceRange,
  WorkbenchModel,
} from "./types";

export const OPR_NAMES: readonly string[] = [
  "返回",
  "取负",
  "+",
  "-",
  "*",
  "/",
  "odd",
  "mod",
  "=",
  "<>",
  "<",
  ">=",
  ">",
  "<=",
];

export const GROUP_NAMES: Record<string, string> = {
  "贯穿例": "贯穿例",
  classic: "经典算法",
  opt: "优化示例",
  runtime: "运行时语义",
  "runtime/backend": "运行时（后端补充）",
  m0: "M0 样例",
  m1: "M1 贯通",
  m3: "M3 课程算法",
  m4: "M4 扩展",
  m6: "M6 验证",
  cminus: "C− 第二语言",
  errors: "运行时出错与警告",
  "compile-errors": "编译错误示例",
  grammar: "文法覆盖",
};

/** 创建带安全 textContent 的 DOM 元素（绝不拼接不可信 HTML，彻底杜绝 XSS）。 */
export function el<K extends keyof HTMLElementTagNameMap>(
  tag: K,
  className?: string,
  text?: string
): HTMLElementTagNameMap[K] {
  const node = document.createElement(tag);
  if (className) node.className = className;
  if (text !== undefined) node.textContent = text;
  return node;
}

export function clearNode(node: Element): void {
  while (node.firstChild) node.removeChild(node.firstChild);
}

export function flattenQuads(funcs: QuadFunction[] | undefined): FlatQuadList {
  const list: FlatQuadList = { funcs: [], quads: [] };
  if (!funcs) return list;
  for (const fn of funcs) {
    list.funcs.push({
      proc: fn.proc,
      level: fn.level,
      start: list.quads.length,
      count: fn.code.length,
    });
    for (const q of fn.code) {
      list.quads.push({
        g: list.quads.length,
        proc: fn.proc,
        index: q.index,
        op: q.op,
        a1: q.a1,
        a2: q.a2,
        res: q.res,
        prov: q.prov,
        line: 0,
      });
    }
  }
  return list;
}

export function provLine(model: WorkbenchModel, id: number): number {
  const p = model.prov[id];
  if (p && p.range && p.range.begin.line > 0) return p.range.begin.line;
  return 0;
}

function procOfPc(model: WorkbenchModel, pc: number): number | undefined {
  for (let k = pc; k < model.pcode.length; k++) {
    const g = model.pcode[k].quad;
    if (g >= 0 && g < model.active.quads.length) return model.active.quads[g].proc;
  }
  return undefined;
}

/** 将 CompileResult 整理为所有 11 个教学面板与 vm.js/stack.js 共用的模型对象。 */
export function buildWorkbenchModel(source: string, res: CompileResult): WorkbenchModel {
  const d = res.dump || { version: 1 };
  const origFuncs = d.quad || [];
  const optFuncs = d.opt_quad || origFuncs;

  const annotatedTree: AnnotatedTreeData | null =
    d.annotated_tree && !Array.isArray(d.annotated_tree) ? d.annotated_tree : null;
  const attributeGraph: AttributeGraphData | null =
    d.attribute_graph && !Array.isArray(d.attribute_graph) ? d.attribute_graph : null;

  const model: WorkbenchModel = {
    source,
    lang: res.lang,
    level: res.level,
    profile: res.profile,
    symbols: {},
    symbolList: d.symtab || [],
    xref: d.xref || [],
    prov: {},
    hasProv: false,
    tokens: d.tokens || [],
    events: d.events || [],
    parseTree: d.parse_tree || [],
    ast: d.ast || [],
    annotatedTree,
    attributeGraph,
    backpatch: d.backpatch || [],
    backpatchBottomUp: d.backpatch_bottom_up || [],
    reductions: d.reductions || [],
    bottomUpEqual: typeof d.bottom_up_equal === "boolean" ? d.bottom_up_equal : null,
    origFuncs,
    optFuncs,
    orig: flattenQuads(origFuncs),
    opt: flattenQuads(optFuncs),
    active: { funcs: [], quads: [] },
    other: { funcs: [], quads: [] },
    pcode: d.pcode || [],
    remarks: res.remarks || [],
    stats: res.stats,
    entryProc: {},
    mainProc: 0,
    slotNames: {},
    tempNames: {},
  };

  for (const sym of model.symbolList) {
    model.symbols[sym.id] = sym;
  }
  if (d.prov) {
    model.hasProv = true;
    for (const p of d.prov) {
      model.prov[p.id] = p;
    }
  }

  model.active = model.level > 0 ? model.opt : model.orig;
  model.other = model.level > 0 ? model.orig : model.opt;

  // 四元式对应的源码行：先查溯源，C− 无溯源时由 P-code 反推
  const pcodeLine: Record<number, number> = {};
  for (const ins of model.pcode) {
    if (ins.quad >= 0 && ins.line > 0 && !pcodeLine[ins.quad]) {
      pcodeLine[ins.quad] = ins.line;
    }
  }
  const lineByProv: Record<number, number> = {};
  for (const q of model.active.quads) {
    q.line = provLine(model, q.prov) || pcodeLine[q.g] || 0;
    if (q.line && q.prov > 0) lineByProv[q.prov] = q.line;
  }
  for (const q of model.other.quads) {
    q.line = provLine(model, q.prov) || lineByProv[q.prov] || 0;
  }

  // 收集过程入口，供 stack.js 显示活动记录名
  const entries: number[] = [];
  if (model.pcode.length > 0 && model.pcode[0].op === "JMP") entries.push(model.pcode[0].a);
  for (const ins of model.pcode) {
    if (ins.op === "CAL") entries.push(ins.a);
  }
  for (const entry of entries) {
    const proc = procOfPc(model, entry);
    if (proc !== undefined) model.entryProc[entry] = proc;
  }
  if (entries.length > 0 && model.entryProc[entries[0]] !== undefined) {
    model.mainProc = model.entryProc[entries[0]];
  } else if (model.active.funcs.length > 0) {
    model.mainProc = model.active.funcs[0].proc;
  }

  // 每个过程活动记录中各偏移对应的变量/数组名
  for (const sym of model.symbolList) {
    if (sym.offset === null || sym.offset === undefined || sym.scope === null || sym.scope === undefined) {
      continue;
    }
    if (!model.slotNames[sym.scope]) model.slotNames[sym.scope] = {};
    const names = model.slotNames[sym.scope];
    if (sym.kind === "Var" || sym.kind === "Param") {
      names[sym.offset] = sym.name;
    } else if (sym.kind === "RefParam") {
      names[sym.offset] = sym.name + "（引用）";
    } else if (sym.kind === "Array" && sym.array && sym.array.dimensions.length > 0) {
      const dim = sym.array.dimensions[0];
      for (let j = 0; j <= dim.upper - dim.lower; j++) {
        names[sym.offset + j] = `${sym.name}[${dim.lower + j}]`;
      }
    }
  }

  // 临时量所在帧偏移
  for (const st of model.pcode) {
    if (st.op !== "STO" || st.l !== 0 || st.quad < 0 || st.quad >= model.active.quads.length) continue;
    const q = model.active.quads[st.quad];
    if (!q.res || q.res.kind !== "Temp") continue;
    if (!model.tempNames[q.proc]) model.tempNames[q.proc] = {};
    const temps = model.tempNames[q.proc];
    const tname = "t" + q.res.value;
    if (temps[st.a] === undefined) temps[st.a] = tname;
    else if (!temps[st.a].split("/").includes(tname)) temps[st.a] += "/" + tname;
  }

  return model;
}

export function procDisplayName(model: WorkbenchModel, procId: number): string {
  const sym = model.symbols[procId];
  if (!sym) return `过程 #${procId}`;
  if (procId === model.mainProc) {
    return model.lang === "cminus" ? "全局区" : `主程序 ${sym.name}`;
  }
  return sym.kind === "Func" ? `函数 ${sym.name}` : `过程 ${sym.name}`;
}

export function operandText(model: WorkbenchModel, o: QuadOperand | undefined): string {
  if (!o || o.kind === "None") return "-";
  if (o.kind === "Const") return String(o.value);
  if (o.kind === "Sym") {
    const sym = model.symbols[o.value];
    return sym ? sym.name : `?${o.value}`;
  }
  if (o.kind === "Temp") return `t${o.value}`;
  if (o.kind === "Label") return `L${o.value}`;
  return String(o.value);
}

export function quadText(
  model: WorkbenchModel,
  q: { op: number; a1: QuadOperand; a2: QuadOperand; res: QuadOperand }
): string {
  const name = QOP_NAMES[q.op] ?? `op${q.op}`;
  return `(${name}, ${operandText(model, q.a1)}, ${operandText(model, q.a2)}, ${operandText(model, q.res)})`;
}

export function instrHelp(ins: PcodeInstr): string {
  const op = ins.op;
  if (op === "LIT") return `把常数 ${ins.a} 压栈`;
  if (op === "LOD") return `把层差 ${ins.l}、偏移 ${ins.a} 的变量值压栈`;
  if (op === "STO") return `栈顶存进层差 ${ins.l}、偏移 ${ins.a} 的变量，退栈`;
  if (op === "CAL") return `调用入口在 ${ins.a} 的过程：建立 SL、DL、RA，B 指向新记录`;
  if (op === "INT") {
    return ins.a >= 0 ? `T 加 ${ins.a}，开辟帧空间` : `T 减 ${-ins.a}，退回空间（值仍留在内存）`;
  }
  if (op === "JMP") return `无条件跳到 ${ins.a}`;
  if (op === "JPC") return `栈顶为 0（条件假）时跳到 ${ins.a}，退栈`;
  if (op === "RED") return `读入一个整数，存进层差 ${ins.l}、偏移 ${ins.a} 的变量`;
  if (op === "WRT") return "输出栈顶，退栈";
  if (op === "LDA") return `把层差 ${ins.l}、偏移 ${ins.a} 的变量地址压栈`;
  if (op === "LDI") return "栈顶是地址，替换为该地址里的值";
  if (op === "STI") return "把栈顶值存进次栈顶给的地址，退两格";
  if (op === "BND") return `检查栈顶下标落在 [${ins.l}, ${ins.a}]`;
  if (op === "OPR") {
    if (ins.a === 0) return "过程返回：T = B-1，P = RA，B = DL";
    if (ins.a === 1) return "栈顶取负";
    if (ins.a === 6) return "栈顶是奇数得 1，否则得 0";
    return `次栈顶 ${OPR_NAMES[ins.a] || "?"} 栈顶，结果留在次栈顶`;
  }
  return "";
}

// ---------------- 跨视图同色联动计算 ----------------

export function emptyLinks(range?: SourceRange): LinkSelection {
  return { lines: {}, orig: {}, opt: {}, pcode: {}, range };
}

function addQuadFamily(model: WorkbenchModel, links: LinkSelection, prov: number): void {
  if (!(prov > 0)) return;
  for (const key of ["orig", "opt"] as const) {
    for (const q of model[key].quads) {
      if (q.prov === prov) {
        links[key][q.g] = true;
        if (q.line > 0) links.lines[q.line] = true;
      }
    }
  }
}

function addPcodeOfQuads(model: WorkbenchModel, links: LinkSelection): void {
  const marked = model.level > 0 ? links.opt : links.orig;
  for (let k = 0; k < model.pcode.length; k++) {
    if (marked[model.pcode[k].quad]) links.pcode[k] = true;
  }
}

export function linksFromLine(model: WorkbenchModel, line: number, range?: SourceRange): LinkSelection {
  const links = emptyLinks(range);
  if (line > 0) links.lines[line] = true;
  for (const key of ["orig", "opt"] as const) {
    for (const q of model[key].quads) {
      if (q.line === line) links[key][q.g] = true;
    }
  }
  for (let k = 0; k < model.pcode.length; k++) {
    if (model.pcode[k].line === line) links.pcode[k] = true;
  }
  return links;
}

export function linksFromRange(model: WorkbenchModel, range: SourceRange | undefined): LinkSelection {
  if (!range || range.begin.line <= 0) return emptyLinks();
  return linksFromLine(model, range.begin.line, range);
}

export function linksFromQuad(model: WorkbenchModel, which: "orig" | "opt", g: number): LinkSelection {
  const links = emptyLinks();
  const q = model[which].quads[g];
  if (!q) return links;
  links[which][g] = true;
  if (q.line > 0) links.lines[q.line] = true;
  const pr = model.prov[q.prov];
  if (pr && pr.range) links.range = pr.range;
  addQuadFamily(model, links, q.prov);
  addPcodeOfQuads(model, links);
  return links;
}

export function linksFromPcode(model: WorkbenchModel, pc: number): LinkSelection {
  const links = emptyLinks();
  const ins = model.pcode[pc];
  if (!ins) return links;
  links.pcode[pc] = true;
  if (ins.line > 0) links.lines[ins.line] = true;
  const q = model.active.quads[ins.quad];
  if (q) {
    links[model.level > 0 ? "opt" : "orig"][q.g] = true;
    const pr = model.prov[q.prov];
    if (pr && pr.range) links.range = pr.range;
    addQuadFamily(model, links, q.prov);
  }
  return links;
}

export function linksFromRemark(model: WorkbenchModel, r: OptRemark): LinkSelection {
  const links = emptyLinks();
  const line = provLine(model, r.prov);
  if (line > 0) links.lines[line] = true;
  const pr = model.prov[r.prov];
  if (pr && pr.range) links.range = pr.range;
  addQuadFamily(model, links, r.prov);
  addPcodeOfQuads(model, links);
  return links;
}

export function linksFromProv(model: WorkbenchModel, prov: number, fallbackRange?: SourceRange): LinkSelection {
  const links = emptyLinks(fallbackRange);
  const pr = model.prov[prov];
  if (pr && pr.range) {
    links.range = pr.range;
    if (pr.range.begin.line > 0) links.lines[pr.range.begin.line] = true;
  } else if (fallbackRange && fallbackRange.begin.line > 0) {
    links.lines[fallbackRange.begin.line] = true;
  }
  addQuadFamily(model, links, prov);
  addPcodeOfQuads(model, links);
  return links;
}
