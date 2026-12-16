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
import type { Diagnostic, SourceLang, SourceRange, SymbolInfo, WorkbenchModel, XrefEntry } from "./types";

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

/** 常见诊断编号中文规则简表（与 src/explain/diag_catalog.cpp 对应，悬停时零延迟可读）。 */
export const DIAG_HINTS: Record<number, { rule: string; hint: string }> = {
  1001: { rule: "L01", hint: "删除非法字符，确认使用源语言允许的标识符、运算符及界符。" },
  1002: { rule: "L02", hint: "赋值和常量定义均使用 :=，关系等号仅用于条件。" },
  1003: { rule: "L03", hint: "将整数字面量限制在 32 位有符号整数范围内。" },
  1004: { rule: "L04", hint: "补齐注释结束定界符 */。" },
  2001: { rule: "P01", hint: "检查当前位置的文法与前一个界符，补齐所需单词。" },
  2002: { rule: "P02", hint: "在缺失位置填写有效标识符。" },
  2003: { rule: "P03", hint: "在程序头、过程头或两条连续语句之间补上分号 ;。" },
  2004: { rule: "P04", hint: "为表达式、形参或实参列表补齐配对的右括号 )。" },
  2005: { rule: "P05", hint: "在 if 条件后补上 then，再写真分支语句。" },
  2006: { rule: "P06", hint: "在 while 条件后补上 do，再写循环体。" },
  2007: { rule: "P07", hint: "为 begin 引入的语句体补上对应的 end。" },
  2008: { rule: "P08", hint: "在目标名称与表达式之间写 :=。" },
  2009: { rule: "P09", hint: "在需要值的位置填写一个合法表达式。" },
  2010: { rule: "P10", hint: "在块或分支中填写一条合法语句。" },
  2011: { rule: "P11", hint: "补上关系运算符及右操作数，或使用 odd 表达式。" },
  2012: { rule: "P12", hint: "移除程序主体结束后的多余单词。" },
  2013: { rule: "P13", hint: "在过程形参或 read/write 列表前补上左括号 (。" },
  2014: { rule: "P14", hint: "在常量声明的 := 后填写整数，例如 const max := 10。" },
  3001: { rule: "S01", hint: "先在可见作用域声明该名字，或检查拼写。" },
  3002: { rule: "S02", hint: "删除重复声明或为其中一项改名。" },
  3003: { rule: "S03", hint: "把赋值或输入目标换成变量或可写形参。" },
  3004: { rule: "S04", hint: "把 call 的目标换成可见过程名。" },
  3005: { rule: "S05", hint: "用变量或常量作为值，调用过程时使用 call。" },
  3006: { rule: "S06", hint: "按过程声明的实参数量与传递方式填写参数。" },
  3007: { rule: "S07", hint: "编译期已知除数为零，请修正除数表达式。" },
  3008: { rule: "S08", hint: "核对是否遗漏读取或调用；如无用途可移除该声明。" },
  3009: { rule: "S02", hint: "内层声明遮蔽外层声明，核对是否有意为之。" },
  3010: { rule: "S10", hint: "检查数组与类型声明或常量下标边界。" },
  3011: { rule: "S11", hint: "检查函数返回值与各控制流路径的 return 语句。" },
  3012: { rule: "C-", hint: "C− 程序入口必须是末尾的 void main(void)。" },
  5000: { rule: "VM", hint: "虚拟机运行时报错，请结合运行栈与当前指令排查。" },
};

export interface HoverContextProvider {
  getLang: () => SourceLang;
  getSource: () => string;
  getModel: () => WorkbenchModel | null;
  getDiagnostics: () => Diagnostic[];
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

  const provideHover: monaco.languages.HoverProvider["provideHover"] = (textModel, position) => {
    const source = ctx.getSource();
    const diags = ctx.getDiagnostics();
    const contents: monaco.IMarkdownString[] = [];
    let hoverRange: monaco.IRange | undefined;

    for (const d of diags) {
      const dr = rangeToMonaco(source, d.range);
      if (positionInRange(position, dr)) {
        const hint = DIAG_HINTS[d.code];
        const sev = d.severity === "warning" ? "警告" : d.severity === "note" ? "提示" : "错误";
        const lines = [`**${sev} E${d.code}**${hint ? `（规则 ${hint.rule}）` : ""}：${d.message}`];
        if (hint) lines.push(`建议：${hint.hint}`);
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
