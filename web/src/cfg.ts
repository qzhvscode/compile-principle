/**
 * 程序名：cfg.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：由四元式划分基本块并构造控制流图（CFG），同时做 DFS 回边检测与前向 DAG 最长路径分层。
 *       划分规则与边标签（T / F / jmp / 顺序落入）与 docs/report/figures/fact_cfg.dot 严格一致。
 */

import type { QuadFunction, QuadItem, QuadOperand, SymbolInfo } from "./types";

export const QOP_NAMES: readonly string[] = [
  "+",
  "-",
  "*",
  "/",
  "mod",
  "neg",
  "odd",
  ":=",
  "j",
  "j=",
  "j<>",
  "j<",
  "j<=",
  "j>",
  "j>=",
  "jz",
  "label",
  "param",
  "call",
  "ret",
  "enter",
  "read",
  "write",
  "nop",
  "retval",
  "loadidx",
  "storeidx",
  "addr",
  "loadind",
  "storeind",
];

const UNCOND_JUMP_OP = 8; // j
const COND_JUMP_OPS = new Set([9, 10, 11, 12, 13, 14, 15]); // j=, j<>, j<, j<=, j>, j>=, jz
const LABEL_OP = 16; // label
const RET_OP = 19; // ret

export interface CfgBlock {
  id: number;
  start: number;
  end: number;
  quads: QuadItem[];
  lines: string[];
  layer: number;
}

export interface CfgEdge {
  from: number;
  to: number;
  label: "T" | "F" | "jmp" | "";
  isBackEdge: boolean;
  isCrossLayer: boolean;
}

export interface FunctionCfg {
  proc: number;
  name: string;
  level: number;
  blocks: CfgBlock[];
  edges: CfgEdge[];
  idxToBlock: Record<number, number>;
}

export function formatOperand(op: QuadOperand | undefined, symNames: Record<number, string>): string {
  if (!op || op.kind === "None") return "-";
  if (op.kind === "Const") return String(op.value);
  if (op.kind === "Sym") return symNames[op.value] ?? `?${op.value}`;
  if (op.kind === "Temp") return `t${op.value}`;
  if (op.kind === "Label") return `L${op.value}`;
  return `(${op.value})`;
}

export function formatQuadLine(q: QuadItem, symNames: Record<number, string>): string {
  const opName = QOP_NAMES[q.op] ?? `op${q.op}`;
  return `${String(q.index).padStart(2, " ")}: (${opName}, ${formatOperand(q.a1, symNames)}, ${formatOperand(q.a2, symNames)}, ${formatOperand(q.res, symNames)})`;
}

function resolveJumpTarget(code: QuadItem[], q: QuadItem): number | null {
  if (!q.res) return null;
  if (q.res.kind === "QuadIndex") {
    const tgt = q.res.value;
    return tgt >= 0 && tgt < code.length ? tgt : null;
  }
  if (q.res.kind === "Label") {
    for (let i = 0; i < code.length; i++) {
      const m = code[i];
      if (m.op === LABEL_OP && m.res && m.res.kind === "Label" && m.res.value === q.res.value) {
        return i;
      }
    }
  }
  return null;
}

/** 按首领算法为单个函数构造基本块与控制流图。 */
export function buildFunctionCfg(
  func: QuadFunction,
  symNames: Record<number, string>
): FunctionCfg {
  const code = func.code || [];
  const n = code.length;
  const leaders = new Set<number>();
  if (n > 0) leaders.add(0);

  for (let i = 0; i < n; i++) {
    const q = code[i];
    const op = q.op;
    if (op === UNCOND_JUMP_OP || COND_JUMP_OPS.has(op)) {
      const tgt = resolveJumpTarget(code, q);
      if (tgt !== null) leaders.add(tgt);
      if (i + 1 < n) leaders.add(i + 1);
    } else if (op === RET_OP && i + 1 < n) {
      leaders.add(i + 1);
    }
  }

  const sortedLeaders = Array.from(leaders).sort((a, b) => a - b);
  const idxToBlock: Record<number, number> = {};
  const blocks: CfgBlock[] = [];

  for (let bid = 0; bid < sortedLeaders.length; bid++) {
    const start = sortedLeaders[bid];
    const end = bid + 1 < sortedLeaders.length ? sortedLeaders[bid + 1] - 1 : n - 1;
    const quads: QuadItem[] = [];
    const lines: string[] = [];
    for (let k = start; k <= end; k++) {
      idxToBlock[k] = bid;
      quads.push(code[k]);
      lines.push(formatQuadLine(code[k], symNames));
    }
    blocks.push({ id: bid, start, end, quads, lines, layer: 0 });
  }

  const rawEdges: { from: number; to: number; label: "T" | "F" | "jmp" | "" }[] = [];
  const adj: number[][] = blocks.map(() => []);

  for (const blk of blocks) {
    const bid = blk.id;
    const lastQ = code[blk.end];
    if (!lastQ) continue;
    const op = lastQ.op;
    if (op === UNCOND_JUMP_OP) {
      const tgt = resolveJumpTarget(code, lastQ);
      if (tgt !== null && idxToBlock[tgt] !== undefined) {
        const to = idxToBlock[tgt];
        rawEdges.push({ from: bid, to, label: "jmp" });
        adj[bid].push(to);
      }
    } else if (COND_JUMP_OPS.has(op)) {
      const tgt = resolveJumpTarget(code, lastQ);
      if (tgt !== null && idxToBlock[tgt] !== undefined) {
        const to = idxToBlock[tgt];
        rawEdges.push({ from: bid, to, label: "T" });
        adj[bid].push(to);
      }
      if (bid + 1 < blocks.length) {
        rawEdges.push({ from: bid, to: bid + 1, label: "F" });
        adj[bid].push(bid + 1);
      }
    } else if (op !== RET_OP) {
      if (bid + 1 < blocks.length) {
        rawEdges.push({ from: bid, to: bid + 1, label: "" });
        adj[bid].push(bid + 1);
      }
    }
  }

  // DFS 标记回边（目标在当前递归栈中）
  const visited = new Set<number>();
  const inStack = new Set<number>();
  const backEdges = new Set<string>();

  const dfs = (u: number): void => {
    visited.add(u);
    inStack.add(u);
    for (const v of adj[u]) {
      if (inStack.has(v)) backEdges.add(`${u}->${v}`);
      else if (!visited.has(v)) dfs(v);
    }
    inStack.delete(u);
  };
  for (const blk of blocks) {
    if (!visited.has(blk.id)) dfs(blk.id);
  }

  const edges: CfgEdge[] = rawEdges.map((e) => ({
    ...e,
    isBackEdge: backEdges.has(`${e.from}->${e.to}`),
    isCrossLayer: false,
  }));

  // 去除回边后的前向 DAG 按最长路径分层
  const layers = new Array<number>(blocks.length).fill(0);
  const fwdEdges = edges.filter((e) => !e.isBackEdge);
  for (let round = 0; round < blocks.length; round++) {
    let changed = false;
    for (const e of fwdEdges) {
      if (layers[e.from] + 1 > layers[e.to]) {
        layers[e.to] = layers[e.from] + 1;
        changed = true;
      }
    }
    if (!changed) break;
  }
  for (let i = 0; i < blocks.length; i++) {
    blocks[i].layer = layers[i];
  }
  for (const e of edges) {
    if (!e.isBackEdge && Math.abs(layers[e.to] - layers[e.from]) > 1) {
      e.isCrossLayer = true;
    }
  }

  return {
    proc: func.proc,
    name: symNames[func.proc] ?? `p${func.proc}`,
    level: func.level,
    blocks,
    edges,
    idxToBlock,
  };
}

/** 为整个模块的所有函数构造 CFG。 */
export function buildModuleCfg(
  funcs: QuadFunction[],
  symbols: SymbolInfo[] | Record<number, SymbolInfo>
): FunctionCfg[] {
  const symNames: Record<number, string> = {};
  if (Array.isArray(symbols)) {
    for (const s of symbols) symNames[s.id] = s.name;
  } else {
    for (const key of Object.keys(symbols)) {
      const s = symbols[Number(key)];
      if (s) symNames[s.id] = s.name;
    }
  }
  return (funcs || []).map((fn) => buildFunctionCfg(fn, symNames));
}
