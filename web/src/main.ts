/**
 * 程序名：main.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：PL/0 Lens 纯浏览器离线工作台总入口：
 *       - 集成 Monaco Editor 0.58.0（Blob Worker 离线运行、PL/0 与 C− 高亮、诊断波浪线与悬停提示）；
 *       - 集成 Emscripten 7.0.5 WASM 编译器（10 秒超时自愈、递增请求号防竞态、300ms 停顿自动编译）；
 *       - 管理 11 大教学阶段面板、双窗口对比槽位、basic/advanced 一键切换与 C− 自动限制；
 *       - 提供新建/打开/保存/另存为与未保存提醒、URL # 分享、浅色/深色主题切换与第三方许可声明。
 */

import * as monaco from "monaco-editor/editor/editor.api.js";
import "monaco-editor/editor/contrib/hover/browser/hoverContribution.js";
import "monaco-editor/editor/contrib/find/browser/findController.js";
import "monaco-editor/editor/contrib/bracketMatching/browser/bracketMatching.js";

import { compareWithTrace, runProgram } from "../js/vm.js";
import { byteOffsetToIndex, columnOf } from "../js/text.js";
import monacoWorkerText from "../dist/monaco_worker.txt";
import compilerWorkerText from "../dist/compiler_worker.txt";
import wasmBase64Text from "../dist/wasm_b64.txt";
import noticesText from "../dist/notices.txt";
import embeddedExamples from "../dist/examples.json";

import { CompilerService, decodeBase64, TRACE_LIMIT, WasmCompilerClient } from "./compiler";
import { diagnosticsToMarkers, rangeToMonaco, registerLanguages } from "./language";
import {
  buildWorkbenchModel,
  clearNode,
  el,
  GROUP_NAMES,
  linksFromLine,
} from "./model";
import type {
  CompileProfile,
  Diagnostic,
  ExampleItem,
  LinkSelection,
  OptLevel,
  PanelId,
  SourceLang,
  SourceRange,
  ThemeMode,
  VmRunResult,
  WorkbenchModel,
} from "./types";

import type { PanelHost } from "./panels/common";
import { TokensPanel } from "./panels/tokens";
import { EventsPanel } from "./panels/events";
import { TreesPanel } from "./panels/trees";
import { AttrsPanel } from "./panels/attrs";
import { SymtabPanel } from "./panels/symtab";
import { BackpatchPanel } from "./panels/backpatch";
import { QuadsPanel } from "./panels/quads";
import { CfgPanel } from "./panels/cfg_view";
import { PcodePanel } from "./panels/pcode";
import { RuntimePanel } from "./panels/runtime";
import { QuizPanel } from "./panels/quiz";

import "./style.css";

interface PanelMeta {
  id: PanelId;
  title: string;
  cminusOk: boolean;
  advancedOnly?: boolean;
}

const PANEL_LIST: readonly PanelMeta[] = [
  { id: "tokens", title: "Token 流", cminusOk: false },
  { id: "events", title: "规范事件与规则栈", cminusOk: false },
  { id: "trees", title: "分析树 / AST", cminusOk: false },
  { id: "attrs", title: "带注释分析树 / 属性依赖图", cminusOk: false, advancedOnly: true },
  { id: "symtab", title: "符号表", cminusOk: true },
  { id: "backpatch", title: "回填账本", cminusOk: false },
  { id: "quads", title: "四元式对比与备注", cminusOk: true },
  { id: "cfg", title: "CFG 控制流图", cminusOk: true },
  { id: "pcode", title: "P-code", cminusOk: true },
  { id: "runtime", title: "运行栈与活动记录", cminusOk: true },
  { id: "quiz", title: "答辩自测", cminusOk: false },
];

const AUTO_COMPILE_MS = 300;
const MAX_SHARE_HASH = 8000;

interface FileHandleLike {
  name: string;
  getFile(): Promise<File>;
  createWritable(): Promise<{ write(text: string): Promise<void>; close(): Promise<void> }>;
}

interface PickerWindow extends Window {
  showOpenFilePicker?: (opts: unknown) => Promise<FileHandleLike[]>;
  showSaveFilePicker?: (opts: unknown) => Promise<FileHandleLike>;
}

// 为 Monaco 0.58 注册离线 Blob Worker（零外部网络请求）
const monacoWorkerUrl = URL.createObjectURL(
  new Blob([monacoWorkerText], { type: "text/javascript" })
);
(self as unknown as { MonacoEnvironment?: { getWorker: () => Worker } }).MonacoEnvironment = {
  getWorker() {
    return new Worker(monacoWorkerUrl);
  },
};

function extOfLang(lang: SourceLang): string {
  return lang === "cminus" ? ".cm" : ".pl0";
}

function langOfName(name: string): SourceLang {
  return /\.cm$/i.test(name) ? "cminus" : "pl0";
}

function encodeSharePayload(obj: Record<string, unknown>): string {
  const bytes = new TextEncoder().encode(JSON.stringify(obj));
  let bin = "";
  for (let i = 0; i < bytes.length; i++) bin += String.fromCharCode(bytes[i]);
  return btoa(bin).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
}

function decodeSharePayload(hash: string): {
  source?: string;
  lang?: SourceLang;
  level?: OptLevel;
  profile?: CompileProfile;
  input?: string;
} | null {
  const clean = hash.replace(/^#/, "").trim();
  if (!clean || !clean.startsWith("code=")) return null;
  const raw = clean.slice(5);
  if (!raw || raw.length > 64000) return null;
  try {
    const pad = raw.length % 4 === 0 ? "" : "=".repeat(4 - (raw.length % 4));
    const bin = atob(raw.replace(/-/g, "+").replace(/_/g, "/") + pad);
    const bytes = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; i++) bytes[i] = bin.charCodeAt(i);
    const data = JSON.parse(new TextDecoder("utf-8").decode(bytes)) as Record<string, unknown>;
    if (!data || typeof data !== "object") return null;
    const out: {
      source?: string;
      lang?: SourceLang;
      level?: OptLevel;
      profile?: CompileProfile;
      input?: string;
    } = {};
    if (typeof data.s === "string") out.source = data.s.replace(/\r\n/g, "\n");
    if (data.l === "pl0" || data.l === "cminus") out.lang = data.l;
    if (data.o === 0 || data.o === 1 || data.o === 2) out.level = data.o;
    if (data.p === "basic" || data.p === "advanced") out.profile = data.p;
    if (typeof data.i === "string") out.input = data.i;
    return out;
  } catch {
    return null;
  }
}

class WorkbenchApp {
  private examples: ExampleItem[] = embeddedExamples as ExampleItem[];
  private client: WasmCompilerClient;
  private compiler: CompilerService;
  private editor!: monaco.editor.IStandaloneCodeEditor;
  private decorations: monaco.editor.IEditorDecorationsCollection | null = null;

  // 状态
  private lang: SourceLang = "pl0";
  private level: OptLevel = 0;
  private profile: CompileProfile = "basic";
  private theme: ThemeMode = "light";
  private model: WorkbenchModel | null = null;
  private diagnostics: Diagnostic[] = [];
  private run: VmRunResult | null = null;
  private currentStep = 0;
  private playTimer: ReturnType<typeof setInterval> | null = null;
  private debounceTimer: ReturnType<typeof setTimeout> | null = null;
  private requestSeq = 0;
  private compiling = false;
  private suppressAutoCompile = false;
  private links: LinkSelection | null = null;
  private execLine = 0;
  private exampleValue = "";

  // 文件状态
  private fileState: {
    name: string;
    handle: FileHandleLike | null;
    saved: string;
    untitled: boolean;
  } = { name: "fact.pl0", handle: null, saved: "", untitled: false };

  // 双槽位视图状态
  private slots: [PanelId | null, PanelId | null] = [null, null];
  private openedAt: [number, number] = [0, 0];
  private openCount = 0;

  // 关键 DOM 引用
  private exampleSelect!: HTMLSelectElement;
  private langSelect!: HTMLSelectElement;
  private levelSelect!: HTMLSelectElement;
  private inputField!: HTMLInputElement;
  private btnBasic!: HTMLButtonElement;
  private btnAdv!: HTMLButtonElement;
  private btnTheme!: HTMLButtonElement;
  private statusBox!: HTMLElement;
  private filenameBox!: HTMLElement;
  private diagBox!: HTMLElement;
  private slider!: HTMLInputElement;
  private regBox!: HTMLElement;
  private outBox!: HTMLElement;
  private checkBox!: HTMLElement;
  private btnReset!: HTMLButtonElement;
  private btnBack!: HTMLButtonElement;
  private btnStep!: HTMLButtonElement;
  private btnLine!: HTMLButtonElement;
  private btnPlay!: HTMLButtonElement;
  private btnEnd!: HTMLButtonElement;
  private speedSelect!: HTMLSelectElement;
  private tabsBar!: HTMLElement;
  private slotsBox!: HTMLElement;
  private slotEls!: [HTMLElement, HTMLElement];
  private slotStore!: HTMLElement;
  private tabButtons = new Map<PanelId, HTMLButtonElement>();
  private dialog!: HTMLDialogElement;
  private dialogText!: HTMLElement;
  private dialogInput!: HTMLInputElement;
  private dialogBtns!: HTMLElement;
  private noticesDialog!: HTMLDialogElement;
  private fileInput!: HTMLInputElement;
  private layoutEl!: HTMLElement;

  // 11 大阶段面板
  private tokensPanel!: TokensPanel;
  private eventsPanel!: EventsPanel;
  private treesPanel!: TreesPanel;
  private attrsPanel!: AttrsPanel;
  private symtabPanel!: SymtabPanel;
  private backpatchPanel!: BackpatchPanel;
  private quadsPanel!: QuadsPanel;
  private cfgPanel!: CfgPanel;
  private pcodePanel!: PcodePanel;
  private runtimePanel!: RuntimePanel;
  private quizPanel!: QuizPanel;
  private panelRoots = new Map<PanelId, HTMLElement>();
  private dirtyPanels = new Set<PanelId>();

  constructor() {
    const wasmBytes = decodeBase64(wasmBase64Text);
    this.client = new WasmCompilerClient(compilerWorkerText, wasmBytes);
    this.compiler = new CompilerService(this.client);

    this.buildDom();
    this.initEditor();
    this.initPanels();
    this.populateExamples();
    this.bindEvents();

    // 默认打开两个教学主视图：四元式对比 + 运行栈与活动记录
    this.putView(0, "quads");
    this.putView(1, "runtime");

    // 优先读取 URL # 分享状态，否则加载默认贯穿例（阶乘）
    const shared = decodeSharePayload(window.location.hash);
    if (shared && shared.source !== undefined) {
      this.lang = shared.lang || "pl0";
      this.level = shared.level ?? 0;
      this.profile = this.lang === "cminus" ? "basic" : shared.profile || "basic";
      this.langSelect.value = this.lang;
      this.levelSelect.value = String(this.level);
      this.inputField.value = shared.input || "";
      this.syncProfileUI();
      this.setEditorSource(shared.source, this.lang);
      this.setFile("分享程序" + extOfLang(this.lang), null, shared.source, false);
      this.exampleSelect.value = "";
      this.exampleValue = "";
      void this.compileAndRun();
    } else if (this.examples.length > 0) {
      this.chooseExample(0);
    }
  }

  private buildDom(): void {
    const app = document.getElementById("app")!;
    clearNode(app);

    // 顶部工具栏
    const header = el("header", "toolbar");
    header.appendChild(el("h1", "", "PL/0 Lens 工作台"));

    const exLbl = el("label", "", "示例 ");
    this.exampleSelect = document.createElement("select");
    this.exampleSelect.id = "example";
    exLbl.appendChild(this.exampleSelect);

    const langLbl = el("label", "", "语言 ");
    this.langSelect = document.createElement("select");
    this.langSelect.id = "lang";
    for (const [v, t] of [
      ["pl0", "PL/0"],
      ["cminus", "C−"],
    ]) {
      const o = document.createElement("option");
      o.value = v;
      o.textContent = t;
      this.langSelect.appendChild(o);
    }
    langLbl.appendChild(this.langSelect);

    const lvlLbl = el("label", "", "优化 ");
    this.levelSelect = document.createElement("select");
    this.levelSelect.id = "level";
    for (const n of [0, 1, 2]) {
      const o = document.createElement("option");
      o.value = String(n);
      o.textContent = `-O${n}`;
      this.levelSelect.appendChild(o);
    }
    lvlLbl.appendChild(this.levelSelect);

    const profBox = el("div", "profile-switch");
    this.btnBasic = el("button", "on", "basic");
    this.btnBasic.id = "btn-profile-basic";
    this.btnBasic.title = "基础档位（默认）";
    this.btnAdv = el("button", "", "advanced");
    this.btnAdv.id = "btn-profile-advanced";
    this.btnAdv.title = "高级档位（带注释分析树、属性依赖图、自底向上回填对比）";
    profBox.append(this.btnBasic, this.btnAdv);

    const inLbl = el("label", "", "输入 ");
    this.inputField = document.createElement("input");
    this.inputField.id = "input";
    this.inputField.placeholder = "如: 5";
    inLbl.appendChild(this.inputField);

    const btnCompile = el("button", "primary", "编译并运行");
    btnCompile.id = "compile";
    btnCompile.title = "立即编译并运行 (Ctrl+Enter)";
    btnCompile.onclick = () => void this.compileAndRun();

    const btnShare = el("button", "toolbar-btn", "分享链接");
    btnShare.id = "btn-share";
    btnShare.title = "把当前程序编码到 URL # 中分享";
    btnShare.onclick = () => this.shareUrl();

    this.btnTheme = el("button", "toolbar-btn", "深色");
    this.btnTheme.id = "btn-theme";
    this.btnTheme.title = "切换浅色/深色主题";
    this.btnTheme.onclick = () => this.toggleTheme();

    const btnNotices = el("button", "toolbar-btn", "许可声明");
    btnNotices.onclick = () => this.noticesDialog.showModal();

    this.statusBox = el("span", "status", "就绪");
    this.statusBox.id = "status";

    header.append(
      exLbl,
      langLbl,
      lvlLbl,
      profBox,
      inLbl,
      btnCompile,
      btnShare,
      this.btnTheme,
      btnNotices,
      this.statusBox
    );

    // 主区域
    this.layoutEl = el("main", "layout");
    this.layoutEl.id = "layout";

    // 左列：源码 + 运行
    const fixed = el("div", "fixed");

    const sourcePanel = el("section", "panel source-panel");
    const srcH2 = el("h2", "", "源程序");
    this.filenameBox = el("span", "filename", "");
    this.filenameBox.id = "filename";
    const fileBtns = el("span", "file-buttons");
    const bNew = el("button", "", "新建");
    bNew.id = "btn-new";
    bNew.onclick = () => this.newFile();
    const bOpen = el("button", "", "打开");
    bOpen.id = "btn-open";
    bOpen.title = "Ctrl+O";
    bOpen.onclick = () => this.openFile();
    const bSave = el("button", "", "保存");
    bSave.id = "btn-save";
    bSave.title = "Ctrl+S";
    bSave.onclick = () => this.saveFile();
    const bSaveAs = el("button", "", "另存为");
    bSaveAs.id = "btn-saveas";
    bSaveAs.title = "Ctrl+Shift+S";
    bSaveAs.onclick = () => this.saveFileAs();
    fileBtns.append(bNew, bOpen, bSave, bSaveAs);
    srcH2.append(this.filenameBox, fileBtns);

    const monacoHost = el("div", "monaco-host");
    monacoHost.id = "monaco-host";
    this.diagBox = el("div", "diagnostics");
    this.diagBox.id = "diagnostics";
    sourcePanel.append(srcH2, monacoHost, this.diagBox);

    const runPanel = el("section", "panel run-panel");
    runPanel.appendChild(el("h2", "", "运行与虚拟机核对"));
    const btns = el("div", "buttons");
    this.btnReset = el("button", "", "⏮");
    this.btnReset.title = "开头 (Home)";
    this.btnBack = el("button", "", "◀");
    this.btnBack.title = "后退一步 (←)";
    this.btnStep = el("button", "", "▶");
    this.btnStep.title = "单步 (→)";
    this.btnLine = el("button", "", "下一行");
    this.btnLine.title = "下一源码行 (↓)";
    this.btnPlay = el("button", "", "播放");
    this.btnPlay.title = "播放/暂停 (空格)";
    this.btnEnd = el("button", "", "⏭");
    this.btnEnd.title = "跳到末尾 (End)";
    this.speedSelect = document.createElement("select");
    this.speedSelect.title = "播放速度";
    for (const [val, txt, sel] of [
      ["600", "慢", false],
      ["200", "中", true],
      ["40", "快", false],
    ] as const) {
      const o = document.createElement("option");
      o.value = val;
      o.textContent = txt;
      if (sel) o.selected = true;
      this.speedSelect.appendChild(o);
    }
    btns.append(
      this.btnReset,
      this.btnBack,
      this.btnStep,
      this.btnLine,
      this.btnPlay,
      this.btnEnd,
      this.speedSelect
    );

    this.slider = document.createElement("input");
    this.slider.type = "range";
    this.slider.className = "slider";
    this.slider.id = "slider";
    this.slider.min = "0";
    this.slider.max = "0";
    this.slider.value = "0";

    this.regBox = el("div", "registers");
    this.regBox.id = "registers";

    const outRow = el("div", "output-row");
    outRow.appendChild(el("span", "label", "输出"));
    this.outBox = el("div", "output");
    this.outBox.id = "output";
    outRow.appendChild(this.outBox);

    this.checkBox = el("div", "check");
    this.checkBox.id = "check";

    runPanel.append(btns, this.slider, this.regBox, outRow, this.checkBox);
    fixed.append(sourcePanel, runPanel);

    const splitter = el("div", "splitter");
    splitter.id = "splitter";
    splitter.title = "拖动调整左右宽度";

    // 右列：11 大阶段面板标签栏 + 双槽位
    const views = el("div", "views");
    this.tabsBar = el("nav", "tabs");
    this.tabsBar.id = "tabs";

    this.slotsBox = el("div", "slots");
    const makeSlot = (idx: 0 | 1): HTMLElement => {
      const sec = el("section", "panel slot empty");
      sec.id = `slot${idx}`;
      const h2 = el("h2", "");
      const title = el("span", "slot-title", "");
      const close = el("button", "close", "×");
      close.title = "关闭此视图";
      close.onclick = () => this.putView(idx, null);
      h2.append(title, close);
      const body = el("div", "slot-body");
      sec.append(h2, body);
      return sec;
    };
    this.slotEls = [makeSlot(0), makeSlot(1)];
    this.slotsBox.append(this.slotEls[0], this.slotEls[1]);
    views.append(this.tabsBar, this.slotsBox);

    this.layoutEl.append(fixed, splitter, views);

    this.slotStore = el("div", "");
    this.slotStore.style.display = "none";

    // 文件对话框
    this.dialog = document.createElement("dialog");
    const form = document.createElement("form");
    form.method = "dialog";
    this.dialogText = el("p", "");
    this.dialogInput = document.createElement("input");
    this.dialogInput.spellcheck = false;
    this.dialogBtns = el("div", "dialog-buttons");
    form.append(this.dialogText, this.dialogInput, this.dialogBtns);
    this.dialog.appendChild(form);

    // 第三方许可弹窗
    this.noticesDialog = document.createElement("dialog");
    const nForm = document.createElement("form");
    nForm.method = "dialog";
    nForm.appendChild(el("p", "strong", "开源许可与第三方组件声明（Monaco Editor 0.58.0）"));
    nForm.appendChild(el("pre", "notices-pre mono", noticesText));
    const nBtns = el("div", "dialog-buttons");
    const nClose = el("button", "primary", "关闭");
    nClose.value = "ok";
    nBtns.appendChild(nClose);
    nForm.appendChild(nBtns);
    this.noticesDialog.appendChild(nForm);

    this.fileInput = document.createElement("input");
    this.fileInput.type = "file";
    this.fileInput.accept = ".pl0,.cm,.txt";
    this.fileInput.hidden = true;

    app.append(header, this.layoutEl, this.slotStore, this.dialog, this.noticesDialog, this.fileInput);
  }

  private initEditor(): void {
    registerLanguages({
      getLang: () => this.lang,
      getSource: () => this.getSource(),
      getModel: () => this.model,
      getDiagnostics: () => this.diagnostics,
      explainDiagCode: (code) => this.compiler.explainDiagCode(code),
    });

    const host = document.getElementById("monaco-host")!;
    const textModel = monaco.editor.createModel("", "pl0");
    textModel.setEOL(monaco.editor.EndOfLineSequence.LF);

    this.editor = monaco.editor.create(host, {
      model: textModel,
      language: "pl0",
      theme: "vs",
      automaticLayout: true,
      minimap: { enabled: false },
      fontSize: 13,
      lineHeight: 20,
      scrollBeyondLastLine: false,
      tabSize: 2,
      renderWhitespace: "none",
      fixedOverflowWidgets: true,
      hover: { enabled: "on", delay: 250 },
    });
    this.decorations = this.editor.createDecorationsCollection([]);

    this.editor.onDidChangeModelContent(() => {
      this.renderFileName();
      if (this.suppressAutoCompile) return;
      this.scheduleAutoCompile();
    });

    this.editor.onDidChangeCursorPosition((ev) => {
      if (!this.model) return;
      if (this.debounceTimer !== null) return;
      this.applyLinks(linksFromLine(this.model, ev.position.lineNumber), false);
    });

    this.editor.addCommand(monaco.KeyMod.CtrlCmd | monaco.KeyCode.Enter, () => {
      void this.compileAndRun();
    });
  }

  private initPanels(): void {
    const host: PanelHost = {
      getModel: () => this.model,
      getRun: () => this.run,
      getCurrentStep: () => this.currentStep,
      getProfile: () => this.profile,
      getCompiler: () => this.compiler,
      applyLinks: (links, scroll = true) => this.applyLinks(links, scroll),
      revealRange: (range) => this.revealRange(range),
      revealLine: (line) => this.revealLine(line),
    };

    this.tokensPanel = new TokensPanel(host);
    this.eventsPanel = new EventsPanel(host);
    this.treesPanel = new TreesPanel(host);
    this.attrsPanel = new AttrsPanel(host);
    this.symtabPanel = new SymtabPanel(host);
    this.backpatchPanel = new BackpatchPanel(host);
    this.quadsPanel = new QuadsPanel(host);
    this.cfgPanel = new CfgPanel(host);
    this.pcodePanel = new PcodePanel(host);
    this.runtimePanel = new RuntimePanel();
    this.quizPanel = new QuizPanel(host);

    const map: [PanelId, HTMLElement][] = [
      ["tokens", this.tokensPanel.root],
      ["events", this.eventsPanel.root],
      ["trees", this.treesPanel.root],
      ["attrs", this.attrsPanel.root],
      ["symtab", this.symtabPanel.root],
      ["backpatch", this.backpatchPanel.root],
      ["quads", this.quadsPanel.root],
      ["cfg", this.cfgPanel.root],
      ["pcode", this.pcodePanel.root],
      ["runtime", this.runtimePanel.root],
      ["quiz", this.quizPanel.root],
    ];
    for (const [id, root] of map) {
      this.panelRoots.set(id, root);
      this.slotStore.appendChild(root);
    }

    for (const meta of PANEL_LIST) {
      const btn = el("button", "tab", meta.title);
      btn.id = `tab-${meta.id}`;
      btn.onclick = () => this.clickTab(meta.id);
      this.tabsBar.appendChild(btn);
      this.tabButtons.set(meta.id, btn);
    }
    this.renderTabs();
  }

  private populateExamples(): void {
    clearNode(this.exampleSelect);
    const blank = document.createElement("option");
    blank.value = "";
    blank.hidden = true;
    this.exampleSelect.appendChild(blank);

    const groups = new Map<string, HTMLOptGroupElement>();
    this.examples.forEach((ex, k) => {
      let grp = groups.get(ex.group);
      if (!grp) {
        grp = document.createElement("optgroup");
        grp.label = GROUP_NAMES[ex.group] || ex.group;
        this.exampleSelect.appendChild(grp);
        groups.set(ex.group, grp);
      }
      const opt = document.createElement("option");
      opt.value = String(k);
      opt.textContent = `${ex.name}：${ex.title}`;
      grp.appendChild(opt);
    });
  }

  private bindEvents(): void {
    this.exampleSelect.onchange = () => {
      const val = this.exampleSelect.value;
      this.exampleSelect.value = this.exampleValue;
      if (!val) return;
      this.guardUnsaved(() => this.chooseExample(Number(val)));
    };

    this.langSelect.onchange = () => {
      const next = this.langSelect.value as SourceLang;
      this.lang = next;
      if (this.lang === "cminus") this.profile = "basic";
      const textModel = this.editor.getModel();
      if (textModel) monaco.editor.setModelLanguage(textModel, this.lang);
      if (this.fileState.untitled) {
        this.setFile("未命名" + extOfLang(this.lang), null, this.fileState.saved, true);
      }
      this.syncProfileUI();
      this.closeDisabledViews();
      void this.compileAndRun();
    };

    this.levelSelect.onchange = () => {
      this.level = Number(this.levelSelect.value) as OptLevel;
      void this.compileAndRun();
    };

    this.btnBasic.onclick = () => this.setProfile("basic");
    this.btnAdv.onclick = () => this.setProfile("advanced");

    this.inputField.onchange = () => this.rerunWithInput();

    this.btnReset.onclick = () => {
      this.stopPlay();
      this.showStep(0);
    };
    this.btnBack.onclick = () => {
      this.stopPlay();
      this.showStep(this.currentStep - 1);
    };
    this.btnStep.onclick = () => {
      this.stopPlay();
      this.showStep(this.currentStep + 1);
    };
    this.btnLine.onclick = () => {
      this.stopPlay();
      this.stepLine();
    };
    this.btnPlay.onclick = () => this.togglePlay();
    this.btnEnd.onclick = () => {
      this.stopPlay();
      this.showStep(this.run ? this.run.snapshots.length - 1 : 0);
    };
    this.slider.oninput = () => {
      this.stopPlay();
      this.showStep(Number(this.slider.value));
    };
    this.speedSelect.onchange = () => {
      if (this.playTimer !== null) {
        this.stopPlay();
        this.togglePlay();
      }
    };

    this.fileInput.onchange = () => this.onFileInputChosen();

    // 拖动左右分隔条
    const splitter = document.getElementById("splitter")!;
    let dragging = false;
    splitter.addEventListener("mousedown", (e) => {
      dragging = true;
      document.body.classList.add("dragging");
      e.preventDefault();
    });
    document.addEventListener("mousemove", (e) => {
      if (!dragging) return;
      const box = this.layoutEl.getBoundingClientRect();
      let left = e.clientX - box.left - 6;
      const max = box.width - 420;
      if (left > max) left = max;
      if (left < 320) left = 320;
      this.layoutEl.style.gridTemplateColumns = `${left}px 7px 1fr`;
    });
    document.addEventListener("mouseup", () => {
      if (!dragging) return;
      dragging = false;
      document.body.classList.remove("dragging");
      this.editor.layout();
      this.runtimePanel.refresh();
    });

    // 全局快捷键
    document.addEventListener("keydown", (e) => {
      if (this.dialog.open || this.noticesDialog.open) return;
      if (e.ctrlKey || e.metaKey) {
        const k = e.key.toLowerCase();
        if (k === "s" && e.shiftKey) {
          e.preventDefault();
          this.saveFileAs();
          return;
        }
        if (k === "s") {
          e.preventDefault();
          this.saveFile();
          return;
        }
        if (k === "o") {
          e.preventDefault();
          this.openFile();
          return;
        }
        if (e.key === "Enter") {
          e.preventDefault();
          void this.compileAndRun();
          return;
        }
      }
      const target = e.target as HTMLElement | null;
      const tag = target?.tagName || "";
      if (tag === "INPUT" || tag === "TEXTAREA" || tag === "SELECT" || target?.closest(".monaco-editor")) {
        return;
      }
      if (!this.run) return;
      if (e.key === "ArrowRight") this.showStep(this.currentStep + 1);
      else if (e.key === "ArrowLeft") this.showStep(this.currentStep - 1);
      else if (e.key === "ArrowDown") this.stepLine();
      else if (e.key === "Home") this.showStep(0);
      else if (e.key === "End") this.showStep(this.run.snapshots.length - 1);
      else if (e.key === " ") this.togglePlay();
      else return;
      e.preventDefault();
    });

    window.addEventListener("beforeunload", (e) => {
      if (this.isModified()) {
        e.preventDefault();
        e.returnValue = "";
      }
    });

    window.addEventListener("hashchange", () => {
      const shared = decodeSharePayload(window.location.hash);
      if (!shared || shared.source === undefined) return;
      this.lang = shared.lang || "pl0";
      this.level = shared.level ?? 0;
      this.profile = this.lang === "cminus" ? "basic" : shared.profile || "basic";
      this.langSelect.value = this.lang;
      this.levelSelect.value = String(this.level);
      this.inputField.value = shared.input || "";
      this.syncProfileUI();
      this.closeDisabledViews();
      this.setEditorSource(shared.source, this.lang);
      this.setFile("分享程序" + extOfLang(this.lang), null, shared.source, false);
      this.exampleSelect.value = "";
      this.exampleValue = "";
      void this.compileAndRun();
    });
  }

  private getSource(): string {
    return this.editor.getValue().replace(/\r\n/g, "\n");
  }

  private setEditorSource(text: string, lang: SourceLang): void {
    this.suppressAutoCompile = true;
    const normalized = text.replace(/\r\n/g, "\n");
    const m = this.editor.getModel();
    if (m) {
      monaco.editor.setModelLanguage(m, lang);
      m.setEOL(monaco.editor.EndOfLineSequence.LF);
      m.setValue(normalized);
    } else {
      this.editor.setValue(normalized);
    }
    this.editor.setScrollTop(0);
    this.editor.setPosition({ lineNumber: 1, column: 1 });
    this.suppressAutoCompile = false;
  }

  private setStatus(text: string, bad = false): void {
    this.statusBox.textContent = text;
    this.statusBox.className = bad ? "status bad" : "status";
  }

  private setProfile(next: CompileProfile): void {
    if (this.lang === "cminus" && next === "advanced") return;
    if (this.profile === next) return;
    this.profile = next;
    this.syncProfileUI();
    this.closeDisabledViews();
    void this.compileAndRun();
  }

  private syncProfileUI(): void {
    const isCm = this.lang === "cminus";
    this.btnAdv.disabled = isCm;
    this.btnAdv.title = isCm
      ? "C− 暂不支持 advanced 档位"
      : "高级档位（带注释分析树、属性依赖图、自底向上回填对比）";
    this.btnBasic.className = this.profile === "basic" ? "on" : "";
    this.btnAdv.className = this.profile === "advanced" ? "on" : "";
    this.renderTabs();
  }

  private toggleTheme(): void {
    this.theme = this.theme === "light" ? "dark" : "light";
    document.documentElement.setAttribute("data-theme", this.theme);
    monaco.editor.setTheme(this.theme === "dark" ? "vs-dark" : "vs");
    this.btnTheme.textContent = this.theme === "dark" ? "浅色" : "深色";
  }

  private chooseExample(idx: number): void {
    const ex = this.examples[idx];
    if (!ex) return;
    this.exampleSelect.value = String(idx);
    this.exampleValue = String(idx);
    this.lang = ex.lang;
    this.level = ex.level;
    if (this.lang === "cminus") this.profile = "basic";
    this.langSelect.value = this.lang;
    this.levelSelect.value = String(this.level);
    this.inputField.value = ex.input.replace(/\s+/g, " ");
    this.syncProfileUI();
    this.closeDisabledViews();
    this.setEditorSource(ex.source, this.lang);
    this.setFile(ex.name + extOfLang(ex.lang), null, ex.source, false);
    void this.compileAndRun();
  }

  private scheduleAutoCompile(): void {
    if (this.debounceTimer !== null) clearTimeout(this.debounceTimer);
    this.setStatus("已修改，稍后自动编译……");
    this.debounceTimer = setTimeout(() => {
      this.debounceTimer = null;
      void this.compileAndRun();
    }, AUTO_COMPILE_MS);
  }

  // ---------------- 编译、运行与逐状态核对 ----------------

  async compileAndRun(): Promise<void> {
    if (this.debounceTimer !== null) {
      clearTimeout(this.debounceTimer);
      this.debounceTimer = null;
    }
    this.stopPlay();
    this.tokensPanel.stop();
    this.eventsPanel.stop();
    this.client.cancelQueued();

    const source = this.getSource();
    const lang = this.lang;
    const level = this.level;
    const profile: CompileProfile = lang === "cminus" ? "basic" : this.profile;
    const input = this.inputField.value;
    const reqId = ++this.requestSeq;
    this.compiling = true;
    this.checkBox.className = "check";
    this.checkBox.textContent = "";
    this.checkBox.title = "";
    this.setStatus("编译中……");

    const res = await this.compiler.compile({ source, lang, level, profile });
    if (reqId !== this.requestSeq) return; // 过期结果严格丢弃
    this.compiling = false;

    this.diagnostics = res.diagnostics || [];
    this.renderDiagnostics(source, this.diagnostics, res.ok ? [] : res.messages || []);

    const textModel = this.editor.getModel();
    if (textModel) {
      monaco.editor.setModelMarkers(textModel, "pl0-lens", diagnosticsToMarkers(source, this.diagnostics));
    }

    if (res.error) {
      this.model = null;
      this.run = null;
      this.links = null;
      this.execLine = 0;
      this.renderAllPanels(null);
      this.clearRunUI();
      this.updateEditorDecorations();
      this.setStatus(res.error, true);
      return;
    }

    if (!res.ok) {
      // 若编译失败但已有部分前置视图（如 tokens / events），仍可构建用于教学观察，同时不运行虚拟机
      this.model = res.dump ? buildWorkbenchModel(source, res) : null;
      this.run = null;
      this.links = null;
      this.execLine = 0;
      this.renderAllPanels(this.model);
      this.clearRunUI();
      this.updateEditorDecorations();
      this.setStatus("编译出错", true);
      return;
    }

    this.model = buildWorkbenchModel(source, res);
    this.links = null;
    this.renderAllPanels(this.model);
    this.startRun(source, lang, level, input, reqId);
  }

  private startRun(
    source: string,
    lang: SourceLang,
    level: OptLevel,
    input: string,
    reqId: number
  ): void {
    const model = this.model;
    if (!model) return;
    const run = runProgram(model.pcode, input, TRACE_LIMIT, true);
    this.run = run;
    this.slider.max = String(Math.max(0, run.snapshots.length - 1));
    this.showStep(0);

    let msg = `编译成功（${model.profile} · -O${model.level}）`;
    if (run.truncated) {
      msg += `，仅回放前 ${run.snapshots.length - 1} 步`;
    }
    this.setStatus(msg, false);

    // 与 WASM 版 D 虚拟机逐步核对
    this.checkBox.className = "check";
    this.checkBox.textContent = "正在与虚拟机核对……";
    this.checkBox.title = "";

    void this.compiler
      .trace({ source, lang, level, input, limit: TRACE_LIMIT })
      .then((trace) => {
        if (reqId !== this.requestSeq || this.run !== run) return;
        if (trace.error) {
          this.checkBox.className = "check bad";
          this.checkBox.textContent = trace.error;
          if (trace.error === "已停止超时执行") {
            this.setStatus("已停止超时执行", true);
          }
          return;
        }
        const cmp = compareWithTrace(run, trace);
        if (cmp.ok) {
          this.checkBox.className = "check ok";
          this.checkBox.textContent = "✔ 与 D 虚拟机逐步一致";
          this.checkBox.title = cmp.message;
        } else {
          this.checkBox.className = "check bad";
          this.checkBox.textContent = "✘ 不一致：" + cmp.message;
        }
      });
  }

  private rerunWithInput(): void {
    if (this.compiling || !this.model || this.debounceTimer !== null) {
      void this.compileAndRun();
      return;
    }
    this.stopPlay();
    this.client.cancelQueued();
    const reqId = ++this.requestSeq;
    this.startRun(this.model.source, this.lang, this.level, this.inputField.value, reqId);
  }

  private renderDiagnostics(source: string, list: Diagnostic[], messages: string[]): void {
    clearNode(this.diagBox);
    if (list.length === 0 && messages.length > 0) {
      for (const m of messages) {
        this.diagBox.appendChild(el("div", "diag-item error", m));
      }
    }
    for (const d of list) {
      const r = rangeToMonaco(source, d.range);
      const fromIdx = d.range ? byteOffsetToIndex(source, d.range.begin.offset) : 0;
      const col = d.range ? columnOf(source, fromIdx) : 1;
      const cls =
        d.severity === "warning"
          ? "diag-item warning"
          : d.severity === "note"
            ? "diag-item note"
            : "diag-item error";
      const sevText = d.severity === "warning" ? "警告" : d.severity === "note" ? "提示" : "错误";
      const row = el(
        "div",
        cls,
        `第 ${r.startLineNumber} 行第 ${col} 列　${sevText} E${d.code}　${d.message}`
      );
      row.onclick = () => {
        this.editor.focus();
        this.editor.setSelection(r);
        this.editor.revealRangeInCenter(r);
      };
      this.diagBox.appendChild(row);
    }
  }

  /** 标记全部阶段面板为待渲染，但仅立刻渲染当前已打开的槽位（按需懒渲染，避免千行程序卡顿）。 */
  private renderAllPanels(model: WorkbenchModel | null): void {
    this.dirtyPanels.clear();
    for (const meta of PANEL_LIST) {
      this.dirtyPanels.add(meta.id);
    }
    // 若 quiz 已打开或已有模型变化，立即通知 quiz 失效旧请求
    if (this.slots[0] !== "quiz" && this.slots[1] !== "quiz") {
      this.quizPanel.onModelChanged(model);
      this.dirtyPanels.delete("quiz");
    }
    if (!model) {
      this.runtimePanel.clear();
      this.dirtyPanels.delete("runtime");
    }
    for (const id of this.slots) {
      if (id) this.renderPanelIfDirty(id);
    }
  }

  private renderPanelIfDirty(id: PanelId): void {
    if (!this.dirtyPanels.has(id)) return;
    this.dirtyPanels.delete(id);
    const m = this.model;
    switch (id) {
      case "tokens":
        this.tokensPanel.render(m);
        break;
      case "events":
        this.eventsPanel.render(m);
        break;
      case "trees":
        this.treesPanel.render(m);
        break;
      case "attrs":
        this.attrsPanel.render(m);
        break;
      case "symtab":
        this.symtabPanel.render(m);
        break;
      case "backpatch":
        this.backpatchPanel.render(m);
        break;
      case "quads":
        this.quadsPanel.render(m);
        if (this.links) this.quadsPanel.applyLinks(this.links, false);
        if (m && this.run) {
          this.quadsPanel.applyExec(m, this.run.snapshots[this.currentStep]);
        }
        break;
      case "cfg":
        this.cfgPanel.render(m);
        break;
      case "pcode":
        this.pcodePanel.render(m);
        if (this.links) this.pcodePanel.applyLinks(this.links, false);
        if (m && this.run) {
          this.pcodePanel.applyExec(m, this.run.snapshots[this.currentStep]);
        }
        break;
      case "runtime":
        if (m && this.run) {
          this.runtimePanel.showSnapshot(m, this.run.snapshots[this.currentStep]);
        } else {
          this.runtimePanel.clear();
        }
        break;
      case "quiz":
        this.quizPanel.onModelChanged(m);
        break;
    }
  }

  private clearRunUI(): void {
    clearNode(this.regBox);
    clearNode(this.outBox);
    this.checkBox.textContent = "";
    this.checkBox.className = "check";
    this.slider.max = "0";
    this.slider.value = "0";
    this.runtimePanel.clear();
  }

  // ---------------- 联动高亮与源码定位 ----------------

  private applyLinks(links: LinkSelection, scroll: boolean): void {
    this.links = links;
    this.quadsPanel.applyLinks(links, scroll);
    this.pcodePanel.applyLinks(links, scroll);
    this.updateEditorDecorations();
    if (scroll) {
      if (links.range && links.range.begin.line > 0) {
        this.revealRange(links.range);
      } else {
        const firstLine = Object.keys(links.lines)[0];
        if (firstLine) this.revealLine(Number(firstLine));
      }
    }
  }

  private revealRange(range: SourceRange | undefined): void {
    if (!range || range.begin.line <= 0) return;
    const r = rangeToMonaco(this.getSource(), range);
    this.editor.revealRangeInCenterIfOutsideViewport(r);
    this.editor.setSelection(r);
  }

  private revealLine(line: number): void {
    if (line <= 0) return;
    this.editor.revealLineInCenterIfOutsideViewport(line);
  }

  private updateEditorDecorations(): void {
    if (!this.decorations) return;
    const textModel = this.editor.getModel();
    if (!textModel) return;
    const maxLine = textModel.getLineCount();
    const decos: monaco.editor.IModelDeltaDecoration[] = [];

    const linkedLines = this.links?.lines || {};
    const seen = new Set<number>();
    for (const key of Object.keys(linkedLines)) {
      const ln = Number(key);
      if (ln >= 1 && ln <= maxLine) seen.add(ln);
    }
    if (this.execLine >= 1 && this.execLine <= maxLine) seen.add(this.execLine);

    for (const ln of seen) {
      const isL = Boolean(linkedLines[ln]);
      const isE = this.execLine === ln;
      const cls =
        isL && isE
          ? "monaco-linked-exec-line"
          : isE
            ? "monaco-exec-line"
            : "monaco-linked-line";
      decos.push({
        range: new monaco.Range(ln, 1, ln, 1),
        options: { isWholeLine: true, className: cls },
      });
    }
    this.decorations.set(decos);
  }

  // ---------------- 虚拟机单步控制 ----------------

  private showStep(k: number): void {
    if (!this.run || !this.model) return;
    const max = this.run.snapshots.length - 1;
    const idx = Math.max(0, Math.min(max, k));
    this.currentStep = idx;
    const snap = this.run.snapshots[idx];
    this.slider.value = String(idx);

    clearNode(this.regBox);
    for (const [name, val] of [
      ["P", snap.p],
      ["B", snap.b],
      ["T", snap.t],
      ["步数", snap.step],
    ] as const) {
      const d = el("div", "");
      d.append(`${name} = `, el("b", "", String(val)));
      this.regBox.appendChild(d);
    }
    let insStr = "-";
    if (snap.i >= 0 && snap.i < this.model.pcode.length) {
      const ins = this.model.pcode[snap.i];
      insStr = `${snap.i}　${ins.op} ${ins.l}, ${ins.a}`;
    }
    const wide = el("div", "wide");
    wide.append("I = ", el("b", "", insStr));
    this.regBox.appendChild(wide);

    clearNode(this.outBox);
    const isLast = idx === max;
    const outCount = isLast ? this.run.output.length : snap.outputCount;
    if (outCount > 0) {
      this.outBox.appendChild(document.createTextNode(this.run.output.slice(0, outCount).join(" ")));
    }
    if (isLast && this.run.error) {
      this.outBox.appendChild(el("span", "err", this.run.error));
    }

    this.runtimePanel.showSnapshot(this.model, snap);
    this.quadsPanel.applyExec(this.model, snap);
    this.pcodePanel.applyExec(this.model, snap);

    this.execLine =
      snap.p >= 0 && snap.p < this.model.pcode.length ? this.model.pcode[snap.p].line : 0;
    this.updateEditorDecorations();
    if (this.execLine > 0) this.revealLine(this.execLine);

    this.btnBack.disabled = idx === 0;
    this.btnReset.disabled = idx === 0;
    this.btnStep.disabled = idx === max;
    this.btnLine.disabled = idx === max;
    this.btnEnd.disabled = idx === max;
  }

  private stepLine(): void {
    if (!this.run || !this.model) return;
    const lineOf = (sIdx: number): number => {
      const s = this.run!.snapshots[sIdx];
      return s.p >= 0 && s.p < this.model!.pcode.length ? this.model!.pcode[s.p].line : 0;
    };
    const startLine = lineOf(this.currentStep);
    let k = this.currentStep + 1;
    while (k < this.run.snapshots.length - 1) {
      const ln = lineOf(k);
      if (ln > 0 && ln !== startLine) break;
      k++;
    }
    this.showStep(k);
  }

  private stopPlay(): void {
    if (this.playTimer !== null) {
      clearInterval(this.playTimer);
      this.playTimer = null;
    }
    this.btnPlay.textContent = "播放";
  }

  private togglePlay(): void {
    if (!this.run) return;
    if (this.playTimer !== null) {
      this.stopPlay();
      return;
    }
    if (this.currentStep >= this.run.snapshots.length - 1) this.showStep(0);
    this.btnPlay.textContent = "暂停";
    this.playTimer = setInterval(() => {
      if (!this.run || this.currentStep >= this.run.snapshots.length - 1) {
        this.stopPlay();
      } else {
        this.showStep(this.currentStep + 1);
      }
    }, Number(this.speedSelect.value));
  }

  // ---------------- 11 大面板双槽位切换与禁用规则 ----------------

  private panelDisabledReason(meta: PanelMeta): string {
    if (this.lang === "cminus" && !meta.cminusOk) return "C− 暂不提供此视图";
    if (meta.advancedOnly && this.profile !== "advanced") {
      return "仅 advanced 档位可用，请在顶部工具栏切换为 advanced";
    }
    return "";
  }

  private renderTabs(): void {
    for (const meta of PANEL_LIST) {
      const btn = this.tabButtons.get(meta.id);
      if (!btn) continue;
      const reason = this.panelDisabledReason(meta);
      const isOpen = this.slots[0] === meta.id || this.slots[1] === meta.id;
      btn.className = isOpen ? "tab on" : "tab";
      btn.disabled = reason.length > 0;
      btn.title = reason || meta.title;
    }
  }

  private closeDisabledViews(): void {
    for (let k = 0; k < 2; k++) {
      const id = this.slots[k];
      if (!id) continue;
      const meta = PANEL_LIST.find((m) => m.id === id);
      if (meta && this.panelDisabledReason(meta)) {
        this.putView(k as 0 | 1, null);
      }
    }
    this.renderTabs();
  }

  private putView(slotIdx: 0 | 1, id: PanelId | null): void {
    const prev = this.slots[slotIdx];
    if (prev !== null) {
      const prevRoot = this.panelRoots.get(prev);
      if (prevRoot) this.slotStore.appendChild(prevRoot);
    }
    this.slots[slotIdx] = id;

    const slotEl = this.slotEls[slotIdx];
    const titleEl = slotEl.querySelector(".slot-title") as HTMLElement;
    const bodyEl = slotEl.querySelector(".slot-body") as HTMLElement;
    clearNode(bodyEl);

    if (id === null) {
      slotEl.className = "panel slot empty";
      titleEl.textContent = "";
    } else {
      const meta = PANEL_LIST.find((m) => m.id === id)!;
      const root = this.panelRoots.get(id)!;
      bodyEl.appendChild(root);
      slotEl.className = "panel slot";
      titleEl.textContent = meta.title;
      this.openCount++;
      this.openedAt[slotIdx] = this.openCount;
    }

    // 如果只开了一个视图，让单槽铺满右侧，投影分辨率体验更宽敞
    const openCountNow = (this.slots[0] ? 1 : 0) + (this.slots[1] ? 1 : 0);
    if (openCountNow === 1) {
      this.slotsBox.className = "slots one-slot";
      this.slotEls[0].style.display = this.slots[0] ? "" : "none";
      this.slotEls[1].style.display = this.slots[1] ? "" : "none";
    } else {
      this.slotsBox.className = "slots";
      this.slotEls[0].style.display = "";
      this.slotEls[1].style.display = "";
    }

    this.renderTabs();
    if (id !== null) {
      this.renderPanelIfDirty(id);
    }
    if (id === "runtime" && this.model && this.run) {
      this.runtimePanel.showSnapshot(this.model, this.run.snapshots[this.currentStep]);
      requestAnimationFrame(() => this.runtimePanel.refresh());
    }
  }

  private clickTab(id: PanelId): void {
    const meta = PANEL_LIST.find((m) => m.id === id);
    if (!meta || this.panelDisabledReason(meta)) return;
    if (this.slots[0] === id) {
      this.putView(0, null);
      return;
    }
    if (this.slots[1] === id) {
      this.putView(1, null);
      return;
    }
    let target: 0 | 1 = 0;
    if (this.slots[0] === null) target = 0;
    else if (this.slots[1] === null) target = 1;
    else target = this.openedAt[0] < this.openedAt[1] ? 0 : 1;
    this.putView(target, id);
  }

  // ---------------- 文件新建/打开/保存/另存为 ----------------

  private isModified(): boolean {
    return this.getSource() !== this.fileState.saved;
  }

  private renderFileName(): void {
    this.filenameBox.textContent = this.fileState.name + (this.isModified() ? " *" : "");
  }

  private setFile(name: string, handle: FileHandleLike | null, saved: string, untitled: boolean): void {
    this.fileState = { name, handle, saved: saved.replace(/\r\n/g, "\n"), untitled };
    this.renderFileName();
  }

  private showDialog(
    text: string,
    inputValue: string | null,
    buttons: { label: string; value: string }[],
    done: (choice: string, value: string) => void
  ): void {
    this.dialogText.textContent = text;
    this.dialogInput.style.display = inputValue === null ? "none" : "";
    this.dialogInput.value = inputValue ?? "";
    clearNode(this.dialogBtns);
    buttons.forEach((b, idx) => {
      const btn = el("button", idx === 0 ? "primary" : "", b.label);
      btn.value = b.value;
      this.dialogBtns.appendChild(btn);
    });
    this.dialog.returnValue = "";
    this.dialog.onclose = () => done(this.dialog.returnValue, this.dialogInput.value);
    this.dialog.showModal();
    if (inputValue !== null) {
      this.dialogInput.focus();
      const dot = this.dialogInput.value.lastIndexOf(".");
      this.dialogInput.setSelectionRange(0, dot > 0 ? dot : this.dialogInput.value.length);
    }
  }

  private guardUnsaved(next: () => void, cancel?: () => void): void {
    if (!this.isModified()) {
      next();
      return;
    }
    this.showDialog(
      `“${this.fileState.name}”修改后尚未保存，是否保存？`,
      null,
      [
        { label: "保存", value: "save" },
        { label: "不保存", value: "drop" },
        { label: "取消", value: "" },
      ],
      (choice) => {
        if (choice === "save") this.saveFile(next, cancel);
        else if (choice === "drop") next();
        else if (cancel) cancel();
      }
    );
  }

  private newFile(): void {
    this.guardUnsaved(() => {
      this.stopPlay();
      this.requestSeq++;
      this.compiling = false;
      this.setEditorSource("", this.lang);
      this.exampleSelect.value = "";
      this.exampleValue = "";
      this.inputField.value = "";
      this.model = null;
      this.run = null;
      this.diagnostics = [];
      this.links = null;
      this.execLine = 0;
      const m = this.editor.getModel();
      if (m) monaco.editor.setModelMarkers(m, "pl0-lens", []);
      this.renderDiagnostics("", [], []);
      this.renderAllPanels(null);
      this.clearRunUI();
      this.updateEditorDecorations();
      this.setStatus("");
      this.setFile("未命名" + extOfLang(this.lang), null, "", true);
      this.editor.focus();
    });
  }

  private loadExternalText(name: string, handle: FileHandleLike | null, text: string): void {
    const lang = langOfName(name);
    this.lang = lang;
    if (lang === "cminus") this.profile = "basic";
    this.langSelect.value = lang;
    this.exampleSelect.value = "";
    this.exampleValue = "";
    this.inputField.value = "";
    this.syncProfileUI();
    this.closeDisabledViews();
    this.setEditorSource(text, lang);
    this.setFile(name, handle, text, false);
    void this.compileAndRun();
  }

  private openFile(): void {
    this.guardUnsaved(() => {
      const pw = window as PickerWindow;
      if (typeof pw.showOpenFilePicker === "function") {
        pw.showOpenFilePicker({
          types: [{ description: "PL/0、C− 程序", accept: { "text/plain": [".pl0", ".cm", ".txt"] } }],
          multiple: false,
        })
          .then(async (handles) => {
            const handle = handles[0];
            const f = await handle.getFile();
            const text = await f.text();
            this.loadExternalText(f.name, handle, text);
          })
          .catch((e: unknown) => {
            const err = e as { name?: string; message?: string };
            if (err?.name !== "AbortError") this.setStatus("打开失败：" + (err?.message || e), true);
          });
        return;
      }
      this.fileInput.click();
    });
  }

  private onFileInputChosen(): void {
    if (!this.fileInput.files || !this.fileInput.files.length) return;
    const f = this.fileInput.files[0];
    this.fileInput.value = "";
    void f.text().then((text) => this.loadExternalText(f.name, null, text));
  }

  private cleanFileName(raw: string): string {
    let name = raw.replace(/[\\/:*?"<>|]/g, "").trim();
    if (!name) return "";
    if (!name.includes(".")) name += extOfLang(this.lang);
    return name;
  }

  private afterSave(name: string, handle: FileHandleLike | null, text: string): void {
    this.setFile(name, handle, text, false);
    this.setStatus("已保存 " + name);
    const nextLang = langOfName(name);
    if (nextLang !== this.lang) {
      this.lang = nextLang;
      if (nextLang === "cminus") this.profile = "basic";
      this.langSelect.value = nextLang;
      const m = this.editor.getModel();
      if (m) monaco.editor.setModelLanguage(m, nextLang);
      this.syncProfileUI();
      this.closeDisabledViews();
      void this.compileAndRun();
    }
  }

  private saveFile(next?: () => void, cancel?: () => void): void {
    const text = this.getSource();
    if (!this.fileState.handle) {
      this.saveFileAs(next, cancel);
      return;
    }
    const handle = this.fileState.handle;
    void handle
      .createWritable()
      .then(async (w) => {
        await w.write(text);
        await w.close();
        this.afterSave(handle.name, handle, text);
        if (next) next();
      })
      .catch((e: unknown) => {
        const err = e as { name?: string; message?: string };
        if (err?.name !== "AbortError") this.setStatus("保存失败：" + (err?.message || e), true);
        if (cancel) cancel();
      });
  }

  private saveFileAs(next?: () => void, cancel?: () => void): void {
    const text = this.getSource();
    const suggested = this.fileState.name || "未命名" + extOfLang(this.lang);
    const pw = window as PickerWindow;
    if (typeof pw.showSaveFilePicker === "function") {
      const pl0 = { description: "PL/0 程序", accept: { "text/plain": [".pl0"] } };
      const cm = { description: "C− 程序", accept: { "text/plain": [".cm"] } };
      pw.showSaveFilePicker({
        suggestedName: suggested,
        types: this.lang === "cminus" ? [cm, pl0] : [pl0, cm],
      })
        .then(async (handle) => {
          const w = await handle.createWritable();
          await w.write(text);
          await w.close();
          this.afterSave(handle.name, handle, text);
          if (next) next();
        })
        .catch((e: unknown) => {
          const err = e as { name?: string; message?: string };
          if (err?.name !== "AbortError") this.setStatus("保存失败：" + (err?.message || e), true);
          if (cancel) cancel();
        });
      return;
    }

    this.showDialog(
      "输入保存文件名",
      suggested,
      [
        { label: "保存", value: "ok" },
        { label: "取消", value: "" },
      ],
      (choice, rawName) => {
        const name = this.cleanFileName(rawName);
        if (choice !== "ok" || !name) {
          if (cancel) cancel();
          return;
        }
        const blob = new Blob([text], { type: "text/plain;charset=utf-8" });
        const url = URL.createObjectURL(blob);
        const a = document.createElement("a");
        a.href = url;
        a.download = name;
        document.body.appendChild(a);
        a.click();
        document.body.removeChild(a);
        setTimeout(() => URL.revokeObjectURL(url), 1000);
        this.afterSave(name, null, text);
        if (next) next();
      }
    );
  }

  // ---------------- URL # 分享 ----------------

  private shareUrl(): void {
    const payload = {
      s: this.getSource(),
      l: this.lang,
      o: this.level,
      p: this.profile,
      i: this.inputField.value,
    };
    const encoded = encodeSharePayload(payload);
    if (encoded.length > MAX_SHARE_HASH) {
      this.setStatus("源程序较长，超过 URL 分享长度上限，请改用「保存」文件方式分享", true);
      return;
    }
    const newHash = "#code=" + encoded;
    try {
      history.replaceState(null, "", newHash);
    } catch {
      window.location.hash = newHash;
    }
    const fullUrl = window.location.href;
    if (navigator.clipboard && typeof navigator.clipboard.writeText === "function") {
      navigator.clipboard
        .writeText(fullUrl)
        .then(() => this.setStatus("已更新地址栏并复制分享链接"))
        .catch(() => this.setStatus("已写入地址栏 #，可直接复制当前网址分享"));
    } else {
      this.setStatus("已写入地址栏 #，可直接复制当前网址分享");
    }
  }
}

window.addEventListener("DOMContentLoaded", () => {
  new WorkbenchApp();
});
