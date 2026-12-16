/**
 * 程序名：language.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：为 Monaco Editor 0.58 注册 PL/0 与 C− 语言支持：
 *       1. Monarch 语法高亮（PL/0 关键字精确取自 grammar/pl0.grammar，不添加注释语法；
 *          C− 关键字与 /* ... *\/ 块注释精确取自 src/cminus/lexer.cpp）；
 *       2. 按 web/js/text.js 将编译器 UTF-8 字节偏移换算为 Monaco 1-based 行列标记，
 *          错误用红波浪线、警告用黄波浪线；
 *       3. 悬停提示：诊断显示编号与规则说明；标识符显示种类、层次、偏移、声明位置与引用次数
 *          （C− 无 xref 时仅展示符号表已有字段）。
 */

import * as monaco from "monaco-editor/editor/editor.api.js";
import { byteOffsetToIndex, columnOf } from "../js/text.js";
import type {
  DiagExplain,
  Diagnostic,
  SourceLang,
  SourceRange,
  SymbolInfo,
  WorkbenchModel,
  XrefEntry,
} from "./types";

export const PL0_KEYWORDS = [
  "program",
  "const",
  "var",
  "procedure",
  "begin",
  "end",
  "if",
  "then",
  "else",
  "while",
  "do",
  "call",
  "read",
  "write",
  "odd",
];

export const CMINUS_KEYWORDS = ["else", "if", "int", "return", "void", "while"];

export const SYM_KIND_ZH: Record<SymbolInfo["kind"], string> = {
  Const: "常量",
  Var: "变量",
  Param: "值形参",
  RefParam: "引用形参",
  Proc: "过程",
  Func: "函数",
  Array: "数组",
};

export interface HoverContextProvider {
  getLang: () => SourceLang;
  getSource: () => string;
  getModel: () => WorkbenchModel | null;
  getDiagnostics: () => Diagnostic[];
  explainDiagCode: (code: number) => Promise<DiagExplain | null>;
}

/** 将源程序 UTF-8 字节区间换算为 Monaco 1-based 行列范围（统一 LF 模型）。 */
export function rangeToMonaco(
  source: string,
  range: SourceRange | undefined
): { startLineNumber: number; startColumn: number; endLineNumber: number; endColumn: number } {
  const lines = source.split("\n");
  const maxLine = Math.max(1, lines.length);
  if (!range || !range.begin) {
    return { startLineNumber: 1, startColumn: 1, endLineNumber: 1, endColumn: 2 };
  }
  const beginOff = Math.max(0, range.begin.offset ?? 0);
  const endOff = Math.max(beginOff, range.end?.offset ?? beginOff);
  const fromIdx = byteOffsetToIndex(source, beginOff);
  let toIdx = byteOffsetToIndex(source, endOff);
  if (toIdx <= fromIdx) toIdx = Math.min(source.length, fromIdx + 1);

  const startLine = Math.min(maxLine, Math.max(1, range.begin.line || lineOfIndex(source, fromIdx)));
  const endLine = Math.min(maxLine, Math.max(startLine, range.end?.line || lineOfIndex(source, toIdx)));
  const startColumn = Math.max(1, columnOf(source, fromIdx));
  let endColumn = Math.max(1, columnOf(source, toIdx));
  if (endLine === startLine && endColumn <= startColumn) {
    endColumn = startColumn + 1;
  }
  return {
    startLineNumber: startLine,
    startColumn,
    endLineNumber: endLine,
    endColumn,
  };
}

function lineOfIndex(text: string, index: number): number {
  let line = 1;
  const lim = Math.min(index, text.length);
  for (let i = 0; i < lim; i++) {
    if (text.charCodeAt(i) === 10) line++;
  }
  return line;
}

/** 将编译器诊断数组转换为 Monaco MarkerData（红波浪线=错误，黄波浪线=警告）。 */
export function diagnosticsToMarkers(source: string, diags: Diagnostic[]): monaco.editor.IMarkerData[] {
  return diags.map((d) => {
    const r = rangeToMonaco(source, d.range);
    let severity = monaco.MarkerSeverity.Error;
    if (d.severity === "warning") severity = monaco.MarkerSeverity.Warning;
    else if (d.severity === "note") severity = monaco.MarkerSeverity.Info;
    return {
      severity,
      code: `E${d.code}`,
      message: `E${d.code} ${d.message}`,
      startLineNumber: r.startLineNumber,
      startColumn: r.startColumn,
      endLineNumber: r.endLineNumber,
      endColumn: r.endColumn,
    };
  });
}

function positionInRange(
  pos: monaco.IPosition,
  r: { startLineNumber: number; startColumn: number; endLineNumber: number; endColumn: number }
): boolean {
  if (pos.lineNumber < r.startLineNumber || pos.lineNumber > r.endLineNumber) return false;
  if (pos.lineNumber === r.startLineNumber && pos.column < r.startColumn) return false;
  if (pos.lineNumber === r.endLineNumber && pos.column > r.endColumn) return false;
  return true;
}

function formatSymbolMarkdown(
  sym: SymbolInfo,
  xref: XrefEntry | undefined,
  source: string,
  hasXref: boolean
): string {
  const kindZh = SYM_KIND_ZH[sym.kind] || sym.kind;
  const parts: string[] = [];
  parts.push(`**${sym.name}**（${kindZh}，\`s${sym.id}\`）`);
  const meta: string[] = [`层次 \`level = ${sym.level}\``];
  if (sym.offset !== null && sym.offset !== undefined) {
    meta.push(`偏移 \`offset = ${sym.offset}\``);
  }
  if (sym.value !== null && sym.value !== undefined) {
    meta.push(`常量值 \`${sym.value}\``);
  }
  if (sym.entry !== null && sym.entry !== undefined) {
    meta.push(`入口 \`${sym.entry}\``);
  }
  if (sym.frame_size !== null && sym.frame_size !== undefined) {
    meta.push(`帧大小 \`${sym.frame_size}\``);
  }
  if (sym.array && sym.array.dimensions.length > 0) {
    const dims = sym.array.dimensions.map((d) => `[${d.lower}..${d.upper}]`).join("");
    meta.push(`维度 \`${dims}\``);
  }
  parts.push(meta.join(" · "));

  if (sym.decl && sym.decl.begin.line > 0) {
    const declR = rangeToMonaco(source, sym.decl);
    parts.push(`声明位置：第 ${declR.startLineNumber} 行第 ${declR.startColumn} 列`);
  }
  if (hasXref) {
    const refs = xref ? xref.references.length : sym.use.references;
    parts.push(
      `引用次数：共 ${refs} 次（读 ${sym.use.reads} · 调用 ${sym.use.calls} · ${sym.use.assigned ? "已赋值" : "未赋值"}）`
    );
  }
  return parts.join("  \n");
}

function findSymbolAtPosition(
  model: WorkbenchModel,
  source: string,
  position: monaco.IPosition,
  word: string | null
): { sym: SymbolInfo; xref?: XrefEntry; range?: monaco.IRange } | null {
  const xrefBySym = new Map<number, XrefEntry>();
  for (const x of model.xref) xrefBySym.set(x.symbol, x);

  // 1. 优先精确匹配 xref 的引用与声明区间（PL/0）
  for (const entry of model.xref) {
    const declR = rangeToMonaco(source, entry.decl);
    if (positionInRange(position, declR)) {
      const sym = model.symbols[entry.symbol];
      if (sym) return { sym, xref: entry, range: declR };
    }
    for (const ref of entry.references) {
      const refR = rangeToMonaco(source, ref.range);
      if (positionInRange(position, refR)) {
        const sym = model.symbols[entry.symbol];
        if (sym) return { sym, xref: entry, range: refR };
      }
    }
  }

  // 2. 匹配 symtab 声明区间（PL/0 与 C− 均有效）
  for (const sym of model.symbolList) {
    if (!sym.decl || sym.decl.begin.line <= 0) continue;
    const declR = rangeToMonaco(source, sym.decl);
    if (positionInRange(position, declR)) {
      return { sym, xref: xrefBySym.get(sym.id), range: declR };
    }
  }

  // 3. C− 无 xref 时按标识符名字回退到符号表已有项
  if (word) {
    const matched = model.symbolList.filter((s) => s.name === word);
    if (matched.length > 0) {
      // 取声明位置在当前行之前且最靠近当前行的符号
      let best = matched[0];
      for (const s of matched) {
        if (s.decl && s.decl.begin.line <= position.lineNumber && s.decl.begin.line >= best.decl.begin.line) {
          best = s;
        }
      }
      return { sym: best, xref: xrefBySym.get(best.id) };
    }
  }

  return null;
}

let registered = false;

/** 注册 PL/0 与 C− 语言、Monarch 高亮以及悬停提示提供器（幂等）。 */
export function registerLanguages(ctx: HoverContextProvider): void {
  if (registered) return;
  registered = true;

  monaco.languages.register({ id: "pl0", aliases: ["PL/0", "pl0"], extensions: [".pl0"] });
  monaco.languages.register({ id: "cminus", aliases: ["C-", "C−", "cminus"], extensions: [".cm"] });

  // PL/0 Monarch 语法高亮：严格按照 grammar/pl0.grammar，不包含注释语法
  monaco.languages.setMonarchTokensProvider("pl0", {
    keywords: PL0_KEYWORDS,
    operators: [":=", "<>", "<=", ">=", "+", "-", "*", "/", "=", "<", ">"],
    symbols: /[=><:+\-*/]+/,
    tokenizer: {
      root: [
        [
          /[a-zA-Z][a-zA-Z0-9]*/,
          {
            cases: {
              "@keywords": "keyword",
              "@default": "identifier",
            },
          },
        ],
        [/[ \t\r\n]+/, "white"],
        [/\d+/, "number"],
        [/:=|<>|<=|>=|[+\-*/=<>]/, "operator"],
        [/[(),;]/, "delimiter"],
      ],
    },
  });

  // C− Monarch 语法高亮：严格按照 src/cminus/lexer.cpp（支持 /* ... */ 块注释）
  monaco.languages.setMonarchTokensProvider("cminus", {
    keywords: CMINUS_KEYWORDS,
    operators: ["==", "!=", "<=", ">=", "+", "-", "*", "/", "<", ">", "="],
    tokenizer: {
      root: [
        [
          /[a-zA-Z]+/,
          {
            cases: {
              "@keywords": "keyword",
              "@default": "identifier",
            },
          },
        ],
        [/[ \t\r\n]+/, "white"],
        [/\/\*/, "comment", "@comment"],
        [/\d+/, "number"],
        [/==|!=|<=|>=|[+\-*/<>=]/, "operator"],
        [/[()[\]{},;]/, "delimiter"],
      ],
      comment: [
        [/[^/*]+/, "comment"],
        [/\*\//, "comment", "@pop"],
        [/[/*]/, "comment"],
      ],
    },
  });

  monaco.languages.setLanguageConfiguration("pl0", {
    brackets: [["(", ")"]],
    autoClosingPairs: [{ open: "(", close: ")" }],
    surroundingPairs: [{ open: "(", close: ")" }],
  });

  monaco.languages.setLanguageConfiguration("cminus", {
    comments: { blockComment: ["/*", "*/"] },
    brackets: [
      ["{", "}"],
      ["[", "]"],
      ["(", ")"],
    ],
    autoClosingPairs: [
      { open: "{", close: "}" },
      { open: "[", close: "]" },
      { open: "(", close: ")" },
      { open: "/*", close: "*/" },
    ],
  });

  const provideHover: monaco.languages.HoverProvider["provideHover"] = async (
    textModel,
    position
  ) => {
    const source = ctx.getSource();
    const diags = ctx.getDiagnostics();
    const contents: monaco.IMarkdownString[] = [];
    let hoverRange: monaco.IRange | undefined;

    for (const d of diags) {
      const dr = rangeToMonaco(source, d.range);
      if (positionInRange(position, dr)) {
        const sev = d.severity === "warning" ? "警告" : d.severity === "note" ? "提示" : "错误";
        let info: DiagExplain | null = null;
        try {
          info = await ctx.explainDiagCode(d.code);
        } catch {
          info = null;
        }
        const lines = [
          `**${sev} E${d.code}**${info?.rule ? `（规则 ${info.rule}）` : ""}：${d.message}`,
        ];
        if (info?.title) lines.push(`规则说明：${info.title}`);
        if (info?.hint) lines.push(`修改建议：${info.hint}`);
        contents.push({ value: lines.join("  \n"), isTrusted: false });
        hoverRange = dr;
      }
    }

    const wbModel = ctx.getModel();
    if (wbModel) {
      const wordInfo = textModel.getWordAtPosition(position);
      const found = findSymbolAtPosition(wbModel, source, position, wordInfo ? wordInfo.word : null);
      if (found) {
        const hasXref = wbModel.lang === "pl0" && wbModel.xref.length > 0;
        contents.push({
          value: formatSymbolMarkdown(found.sym, found.xref, source, hasXref),
          isTrusted: false,
        });
        if (!hoverRange && found.range) hoverRange = found.range;
      }
    }

    if (contents.length === 0) return null;
    return { range: hoverRange, contents };
  };

  monaco.languages.registerHoverProvider("pl0", { provideHover });
  monaco.languages.registerHoverProvider("cminus", { provideHover });
}
