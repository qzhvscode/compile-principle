/**
 * 程序名：types.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：定义编译器 JSON 协议、工作台编译模型、联动状态与运行快照的严格 TypeScript 类型。
 */

export type SourceLang = "pl0" | "cminus";
export type CompileProfile = "basic" | "advanced";
export type OptLevel = 0 | 1 | 2;
export type ThemeMode = "light" | "dark";

export interface SourcePos {
  line: number;
  col: number;
  offset: number;
}

export interface SourceRange {
  file: number;
  begin: SourcePos;
  end: SourcePos;
}

export interface Diagnostic {
  code: number;
  severity: "note" | "warning" | "error" | "fatal";
  message: string;
  range?: SourceRange;
}

export interface OptRemark {
  pass: string;
  kind: "applied" | "missed";
  proc: number;
  quad: number;
  prov: number;
  message: string;
}

export interface OptStats {
  level: number;
  before: number;
  after: number;
}

export interface TokenItem {
  kind: number;
  name: string;
  lexeme: string;
  value: number;
  range: SourceRange;
  prov: number;
}

export interface EventItem {
  seq: number;
  kind: "Token" | "Enter" | "Exit" | "Action" | "Error";
  id: number;
  token: number | null;
  range: SourceRange;
  prov: number;
}

export interface ParseTreeNode {
  id: number;
  parent: number | null;
  children: number[];
  range: SourceRange;
  kind: "Rule" | "Token" | "Marker";
  rule: string | null;
  token_kind: string | null;
  action: string | null;
  token: number | null;
  lexeme: string | null;
}

export interface AstNode {
  id: number;
  parent: number | null;
  children: number[];
  range: SourceRange;
  kind: string;
  text: string | null;
  sym: number | null;
}

export interface AttrInstance {
  id: number;
  node: number;
  name: string;
  value: string;
}

export interface AnnotatedTreeData {
  nodes: ParseTreeNode[];
  attributes: AttrInstance[];
}

export interface AttrPatchLink {
  seq: number;
  proc: number;
  target: number;
  sites: number[];
}

export interface AttrEdge {
  from: number;
  to: number;
  rule: string;
  is_backpatch: boolean;
  patch: AttrPatchLink | null;
}

export interface AttributeGraphData {
  attributes: AttrInstance[];
  edges: AttrEdge[];
}

export interface ArrayDim {
  lower: number;
  upper: number;
}

export interface SymbolInfo {
  id: number;
  name_id: number | null;
  name: string;
  kind: "Const" | "Var" | "Param" | "RefParam" | "Proc" | "Func" | "Array";
  scope: number | null;
  level: number;
  offset: number | null;
  value: number | null;
  entry: number | null;
  frame_size: number | null;
  params: number[];
  use: {
    references: number;
    reads: number;
    calls: number;
    assigned: boolean;
  };
  array: {
    dimensions: ArrayDim[];
    element_size: number;
  } | null;
  decl: SourceRange;
  prov: number;
  hidden: boolean;
}

export interface XrefRef {
  range: SourceRange;
  prov: number;
  use: "read" | "write" | "call";
  level_diff: number;
}

export interface XrefEntry {
  symbol: number;
  name_id: number;
  name: string;
  kind: SymbolInfo["kind"];
  level: number;
  offset: number | null;
  decl: SourceRange;
  prov: number;
  references: XrefRef[];
}

export interface QuadOperand {
  kind: "None" | "Const" | "Sym" | "Temp" | "Label" | "QuadIndex";
  value: number;
}

export interface QuadItem {
  index: number;
  op: number;
  a1: QuadOperand;
  a2: QuadOperand;
  res: QuadOperand;
  prov: number;
}

export interface QuadFunction {
  proc: number;
  level: number;
  prov: number;
  code: QuadItem[];
}

export interface PatchChange {
  index: number;
  before: QuadOperand;
  after: QuadOperand;
}

export interface PatchEntry {
  seq: number;
  op: "makelist" | "merge" | "backpatch";
  proc: number;
  prov: number;
  inputs: number[][];
  sites: number[];
  target: number | null;
  changes: PatchChange[];
}

export interface ReductionItem {
  seq: number;
  rule: string;
  stack_before: number;
  stack_after: number;
  actions: string[];
  range: SourceRange;
}

export interface PcodeInstr {
  op: string;
  l: number;
  a: number;
  line: number;
  quad: number;
  prov?: number;
}

export interface ProvRecord {
  id: number;
  stage?: string;
  range?: SourceRange;
  parents?: number[];
}

export interface DumpPayload {
  version: number;
  profile?: CompileProfile;
  tokens?: TokenItem[];
  events?: EventItem[];
  parse_tree?: ParseTreeNode[];
  ast?: AstNode[];
  annotated_tree?: AnnotatedTreeData | [];
  attribute_graph?: AttributeGraphData | [];
  symtab?: SymbolInfo[];
  xref?: XrefEntry[];
  quad?: QuadFunction[];
  opt_quad?: QuadFunction[];
  backpatch?: PatchEntry[];
  backpatch_bottom_up?: PatchEntry[];
  reductions?: ReductionItem[];
  bottom_up_equal?: boolean;
  pcode?: PcodeInstr[];
  prov?: ProvRecord[];
}

export interface CompileResult {
  ok: boolean;
  lang: SourceLang;
  level: OptLevel;
  profile: CompileProfile;
  diagnostics: Diagnostic[];
  remarks: OptRemark[];
  stats: OptStats | null;
  messages: string[];
  dump?: DumpPayload;
  error?: string;
}

export interface TraceFinal {
  output?: number[];
  steps?: number;
  calls?: number;
  linkHops?: number;
  peakStack?: number;
  inputsRead?: number;
  error?: string;
}

export interface TraceResult {
  records: [number, number, number][];
  limit: number;
  traceError: string;
  final: TraceFinal;
  error?: string;
}

export interface QuizChoice {
  id: string;
  text: string;
}

export interface QuizEvidence {
  view: string;
  keys: string[];
  ranges: SourceRange[];
  prov: number[];
}

export type QuizAnswerForm = "single" | "multiple" | "integer" | "sequence" | "text";

export interface QuizQuestion {
  id: string;
  kind: string;
  chapter: string;
  difficulty: number;
  prompt: string;
  excerpt: string;
  form: QuizAnswerForm;
  choices: QuizChoice[];
  evidence: QuizEvidence[];
}

export interface QuizPayload {
  version: number;
  profile: CompileProfile;
  quiz: {
    seed: number;
    questions: QuizQuestion[];
  };
}

export interface GradeVerdict {
  question: string;
  correct: boolean;
  expected: string[];
  given: string[];
  first_mismatch: number | null;
  explanation: string;
  evidence: QuizEvidence[];
}

export interface GradePayload {
  version: number;
  profile: CompileProfile;
  grade: GradeVerdict[];
}

export interface DiagExplain {
  code: number;
  severity: string;
  rule: string;
  title: string;
  example: string;
  hint: string;
}

export interface ExampleItem {
  group: string;
  name: string;
  title: string;
  lang: SourceLang;
  level: OptLevel;
  input: string;
  expect: string;
  source: string;
}

export interface FlatQuad {
  g: number;
  proc: number;
  index: number;
  op: number;
  a1: QuadOperand;
  a2: QuadOperand;
  res: QuadOperand;
  prov: number;
  line: number;
}

export interface FlatFuncSpan {
  proc: number;
  level: number;
  start: number;
  count: number;
}

export interface FlatQuadList {
  funcs: FlatFuncSpan[];
  quads: FlatQuad[];
}

export interface VmFrame {
  base: number;
  level: number;
  entry: number;
  size: number;
}

export interface VmSnapshot {
  step: number;
  p: number;
  i: number;
  b: number;
  t: number;
  calls: number;
  outputCount: number;
  consumed: number;
  writes: number[];
  accessed: number;
  frames: VmFrame[];
  stack?: number[];
}

export interface VmRunResult {
  snapshots: VmSnapshot[];
  output: number[];
  steps: number;
  error: string;
  halted: boolean;
  truncated: boolean;
  peak: number;
  calls: number;
}

export interface LinkSelection {
  lines: Record<number, boolean>;
  orig: Record<number, boolean>;
  opt: Record<number, boolean>;
  pcode: Record<number, boolean>;
  range?: SourceRange;
}

export interface WorkbenchModel {
  source: string;
  lang: SourceLang;
  level: OptLevel;
  profile: CompileProfile;
  symbols: Record<number, SymbolInfo>;
  symbolList: SymbolInfo[];
  xref: XrefEntry[];
  prov: Record<number, ProvRecord>;
  hasProv: boolean;
  tokens: TokenItem[];
  events: EventItem[];
  parseTree: ParseTreeNode[];
  ast: AstNode[];
  annotatedTree: AnnotatedTreeData | null;
  attributeGraph: AttributeGraphData | null;
  backpatch: PatchEntry[];
  backpatchBottomUp: PatchEntry[];
  reductions: ReductionItem[];
  bottomUpEqual: boolean | null;
  origFuncs: QuadFunction[];
  optFuncs: QuadFunction[];
  orig: FlatQuadList;
  opt: FlatQuadList;
  active: FlatQuadList;
  other: FlatQuadList;
  pcode: PcodeInstr[];
  remarks: OptRemark[];
  stats: OptStats | null;
  entryProc: Record<number, number>;
  mainProc: number;
  slotNames: Record<number, Record<number, string>>;
  tempNames: Record<number, Record<number, string>>;
}

export type PanelId =
  | "tokens"
  | "events"
  | "trees"
  | "attrs"
  | "symtab"
  | "backpatch"
  | "quads"
  | "cfg"
  | "pcode"
  | "runtime"
  | "quiz";
