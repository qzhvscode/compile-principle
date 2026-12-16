/**
 * 程序名：compiler.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：封装与 WebAssembly 编译器 Worker 的交互：
 *       - 调用命令与 web/server.py 保持一致（dump / trace / run / quiz / explain）；
 *       - 从 stderr JSON 行提取诊断与优化备注，返回与 server.py 相同结构的结果；
 *       - 10 秒超时自动 terminate() 并重建 Worker，向界面提示「已停止超时执行」；
 *       - 支持递增请求号丢弃过期结果，防止快速连续编译/核对时产生竞态。
 */

import type {
  CompileProfile,
  CompileResult,
  DiagExplain,
  Diagnostic,
  DumpPayload,
  GradePayload,
  OptLevel,
  OptRemark,
  OptStats,
  QuizPayload,
  SourceLang,
  TraceFinal,
  TraceResult,
} from "./types";

export const TRACE_LIMIT = 20000;
export const EXEC_TIMEOUT_MS = 10000;

export const PL0_BASIC_VIEWS = [
  "tokens",
  "events",
  "parse_tree",
  "ast",
  "symtab",
  "xref",
  "quad",
  "opt_quad",
  "backpatch",
  "pcode",
  "prov",
].join(",");

export const PL0_ADVANCED_VIEWS = [
  PL0_BASIC_VIEWS,
  "annotated_tree",
  "attribute_graph",
  "backpatch_bottom_up",
  "reductions",
  "bottom_up_equal",
].join(",");

export const CMINUS_VIEWS = "quad,opt_quad,pcode,symtab";

const TRACE_LINE_RE = /^step=(\d+) PC=(-?\d+) B=(-?\d+) T=(-?\d+) (\S+) (-?\d+),(-?\d+)/;

/** 从标准错误或标准输出中提取按行排列的 JSON 对象，其余非空行原样保留。 */
export function parseJsonLines(text: string): { objects: Record<string, unknown>[]; others: string[] } {
  const objects: Record<string, unknown>[] = [];
  const others: string[] = [];
  for (const raw of String(text || "").split(/\r?\n/)) {
    const line = raw.trim();
    if (!line) continue;
    if (line.startsWith("{")) {
      try {
        const obj = JSON.parse(line) as Record<string, unknown>;
        if (obj && typeof obj === "object" && !Array.isArray(obj)) {
          objects.push(obj);
          continue;
        }
      } catch {
        // 非法 JSON 行，按普通文本保留
      }
    }
    others.push(line);
  }
  return { objects, others };
}

/** 将输入框中的空白/逗号分隔数字整理为传给 pl0 stdin 的按行文本。 */
export function normalizeInputStdin(inputText: string): string {
  const tokens = String(inputText || "")
    .split(/[\s,]+/)
    .filter((s) => s.length > 0);
  return tokens.join("\n") + "\n";
}

/** 构造 dump 命令参数（与 web/server.py 协议对齐，并按档位扩展教学视图）。 */
export function buildCompileArgs(
  lang: SourceLang,
  level: OptLevel,
  profile: CompileProfile,
  viewsOverride?: string
): { fileName: string; args: string[]; effectiveProfile: CompileProfile } {
  const fileName = lang === "cminus" ? "prog.cm" : "prog.pl0";
  const effectiveProfile: CompileProfile = lang === "cminus" ? "basic" : profile;
  const views =
    viewsOverride ??
    (lang === "cminus"
      ? CMINUS_VIEWS
      : effectiveProfile === "advanced"
        ? PL0_ADVANCED_VIEWS
        : PL0_BASIC_VIEWS);

  const args = ["dump", fileName, `-O${level}`, "--remarks", `--what=${views}`, "--json"];
  if (lang === "pl0" && effectiveProfile === "advanced") {
    args.push("--profile=advanced");
  }
  return { fileName, args, effectiveProfile };
}

/** 将 pl0 dump 执行结果解析为与 server.py /api/compile 一致的数据结构。 */
export function parseCompileOutput(
  lang: SourceLang,
  level: OptLevel,
  profile: CompileProfile,
  raw: { code: number; stdout: string; stderr: string; error?: string }
): CompileResult {
  const { objects, others } = parseJsonLines(raw.stderr);
  if (raw.error) others.push(raw.error);

  const diagnostics: Diagnostic[] = [];
  let remarks: OptRemark[] = [];
  let stats: OptStats | null = null;

  for (const obj of objects) {
    if (Array.isArray(obj.diagnostics)) {
      diagnostics.push(...(obj.diagnostics as Diagnostic[]));
    }
    if (Array.isArray(obj.remarks)) {
      remarks = obj.remarks as OptRemark[];
      stats = {
        level: Number(obj.level ?? level),
        before: Number(obj.quads_before ?? 0),
        after: Number(obj.quads_after ?? 0),
      };
    }
    if (typeof obj.error === "string" && obj.error) {
      others.push(obj.error);
    }
  }

  let dump: DumpPayload | undefined;
  const trimmedOut = raw.stdout.trim();
  if (trimmedOut.startsWith("{")) {
    try {
      dump = JSON.parse(trimmedOut) as DumpPayload;
    } catch {
      // 输出非完整 JSON 时忽略
    }
  }

  const ok = raw.code === 0 && !raw.error && dump !== undefined;
  const result: CompileResult = {
    ok,
    lang,
    level,
    profile,
    diagnostics,
    remarks,
    stats,
    messages: others,
  };
  if (dump !== undefined) {
    result.dump = dump;
  }
  if (raw.error) {
    result.error = raw.error;
  }
  return result;
}

/** 将 pl0 trace + pl0 run --json 输出解析为与 server.py /api/trace 一致的数据结构。 */
export function parseTraceOutput(
  traceRaw: { code: number; stdout: string; stderr: string; error?: string },
  runRaw: { code: number; stdout: string; stderr: string; error?: string },
  limit = TRACE_LIMIT
): TraceResult {
  if (traceRaw.error) {
    return { records: [], limit, traceError: traceRaw.error, final: { error: traceRaw.error }, error: traceRaw.error };
  }
  if (runRaw.error) {
    return { records: [], limit, traceError: runRaw.error, final: { error: runRaw.error }, error: runRaw.error };
  }

  const records: [number, number, number][] = [];
  let traceError = "";
  for (const line of traceRaw.stderr.split(/\r?\n/)) {
    const m = TRACE_LINE_RE.exec(line);
    if (m) {
      records.push([Number(m[2]), Number(m[3]), Number(m[4])]);
    } else if (line.trim()) {
      traceError = line.trim();
    }
  }

  let final: TraceFinal | null = null;
  const { objects, others } = parseJsonLines(runRaw.stdout + "\n" + runRaw.stderr);
  for (const obj of objects) {
    if ("output" in obj || "error" in obj) {
      final = obj as unknown as TraceFinal;
    }
  }
  if (!final) {
    final = { error: others.join(" ") || "pl0 run 没有给出结果" };
  }
  return { records, limit, traceError, final };
}

export interface CommandOutput {
  code: number;
  stdout: string;
  stderr: string;
  error?: string;
}

export interface CommandRunner {
  exec(
    args: string[],
    files: Record<string, string>,
    stdin?: string,
    timeoutMs?: number
  ): Promise<CommandOutput>;
}

interface PendingJob {
  id: number;
  args: string[];
  files: Record<string, string>;
  stdin: string;
  timeoutMs: number;
  resolve: (out: CommandOutput) => void;
}

/** 基于 Blob URL 的浏览器 Worker 编译器客户端，支持 10 秒超时强杀与自动重建。 */
export class WasmCompilerClient implements CommandRunner {
  private workerUrl: string;
  private wasmBytes: Uint8Array;
  private worker: Worker | null = null;
  private readyPromise: Promise<void> | null = null;
  private nextId = 1;
  private activeJob: PendingJob | null = null;
  private activeTimer: ReturnType<typeof setTimeout> | null = null;
  private queue: PendingJob[] = [];

  constructor(workerScriptText: string, wasmBytes: Uint8Array) {
    this.wasmBytes = wasmBytes;
    const blob = new Blob([workerScriptText], { type: "text/javascript" });
    this.workerUrl = URL.createObjectURL(blob);
    this.spawnWorker();
  }

  private spawnWorker(): Promise<void> {
    if (this.worker) {
      try {
        this.worker.terminate();
      } catch {
        // 忽略关闭异常
      }
      this.worker = null;
    }
    const w = new Worker(this.workerUrl);
    this.worker = w;

    this.readyPromise = new Promise<void>((resolve, reject) => {
      const onInit = (ev: MessageEvent) => {
        const data = ev.data as { type?: string; error?: string };
        if (data.type === "ready") {
          w.removeEventListener("message", onInit);
          w.addEventListener("message", this.onWorkerMessage);
          resolve();
        } else if (data.type === "init-error") {
          w.removeEventListener("message", onInit);
          reject(new Error(data.error || "WebAssembly 初始化失败"));
        }
      };
      w.addEventListener("message", onInit);
      w.onerror = (e) => {
        if (this.activeJob) {
          this.finishActive({
            code: 1,
            stdout: "",
            stderr: "",
            error: e.message || "编译器 Worker 异常",
          });
        }
      };
      // 复制一份底层 ArrayBuffer 发送给 Worker，保留本地 wasmBytes 以便超时后重建
      const copy = this.wasmBytes.slice().buffer;
      w.postMessage({ type: "init", wasmBytes: copy }, [copy]);
    });
    return this.readyPromise;
  }

  private onWorkerMessage = (ev: MessageEvent) => {
    const data = ev.data as {
      type?: string;
      id?: number;
      code?: number;
      stdout?: string;
      stderr?: string;
      error?: string;
    };
    if (data.type !== "result") return;
    if (!this.activeJob || data.id !== this.activeJob.id) return;
    this.finishActive({
      code: Number(data.code ?? 1),
      stdout: data.stdout || "",
      stderr: data.stderr || "",
      error: data.error,
    });
  };

  private finishActive(result: CommandOutput): void {
    if (this.activeTimer !== null) {
      clearTimeout(this.activeTimer);
      this.activeTimer = null;
    }
    const job = this.activeJob;
    this.activeJob = null;
    if (job) job.resolve(result);
    this.pump();
  }

  private pump(): void {
    if (this.activeJob || this.queue.length === 0) return;
    const job = this.queue.shift()!;
    this.activeJob = job;

    const ready = this.readyPromise || this.spawnWorker();
    ready
      .then(() => {
        if (this.activeJob !== job || !this.worker) return;
        this.activeTimer = setTimeout(() => {
          if (this.activeJob !== job) return;
          // 超过 10 秒：强杀并立即重建 Worker，返回超时提示
          this.spawnWorker();
          this.finishActive({
            code: 1,
            stdout: "",
            stderr: "",
            error: "已停止超时执行",
          });
        }, job.timeoutMs);

        this.worker.postMessage({
          type: "exec",
          id: job.id,
          args: job.args,
          files: job.files,
          stdin: job.stdin,
        });
      })
      .catch((err: unknown) => {
        if (this.activeJob !== job) return;
        this.finishActive({
          code: 1,
          stdout: "",
          stderr: "",
          error: err instanceof Error ? err.message : String(err),
        });
      });
  }

  exec(
    args: string[],
    files: Record<string, string>,
    stdin = "",
    timeoutMs = EXEC_TIMEOUT_MS
  ): Promise<CommandOutput> {
    return new Promise<CommandOutput>((resolve) => {
      const id = this.nextId++;
      this.queue.push({ id, args, files, stdin, timeoutMs, resolve });
      this.pump();
    });
  }

  /** 清空尚未执行的排队命令（例如用户发起了新的编译请求），正在跑的让它尽快结束或超时。 */
  cancelQueued(): void {
    while (this.queue.length > 0) {
      const job = this.queue.shift()!;
      job.resolve({ code: 1, stdout: "", stderr: "", error: "已取消过期请求" });
    }
  }

  dispose(): void {
    this.cancelQueued();
    if (this.worker) {
      this.worker.terminate();
      this.worker = null;
    }
    URL.revokeObjectURL(this.workerUrl);
  }
}

/** 高层编译器门面：同时可用于浏览器 Worker 与 Node 测试。 */
export class CompilerService {
  private explainCache = new Map<number, DiagExplain | null>();

  constructor(private runner: CommandRunner) {}

  async compile(params: {
    source: string;
    lang: SourceLang;
    level: OptLevel;
    profile: CompileProfile;
    viewsOverride?: string;
  }): Promise<CompileResult> {
    const { fileName, args, effectiveProfile } = buildCompileArgs(
      params.lang,
      params.level,
      params.profile,
      params.viewsOverride
    );
    const normalized = params.source.replace(/\r\n/g, "\n");
    const raw = await this.runner.exec(args, { [fileName]: normalized }, "");
    return parseCompileOutput(params.lang, params.level, effectiveProfile, raw);
  }

  async trace(params: {
    source: string;
    lang: SourceLang;
    level: OptLevel;
    input: string;
    limit?: number;
  }): Promise<TraceResult> {
    const fileName = params.lang === "cminus" ? "prog.cm" : "prog.pl0";
    const normalized = params.source.replace(/\r\n/g, "\n");
    const stdin = normalizeInputStdin(params.input);
    const limit = params.limit ?? TRACE_LIMIT;
    const levelFlag = `-O${params.level}`;

    const traceRaw = await this.runner.exec(
      ["trace", fileName, levelFlag, `--max-steps=${limit}`],
      { [fileName]: normalized },
      stdin
    );
    if (traceRaw.error) {
      return parseTraceOutput(traceRaw, traceRaw, limit);
    }
    const runRaw = await this.runner.exec(
      ["run", fileName, levelFlag, "--json"],
      { [fileName]: normalized },
      stdin
    );
    return parseTraceOutput(traceRaw, runRaw, limit);
  }

  async generateQuiz(params: {
    source: string;
    profile: CompileProfile;
    seed: number;
    count: number;
    topic?: string;
  }): Promise<{ ok: boolean; payload?: QuizPayload; error?: string }> {
    const normalized = params.source.replace(/\r\n/g, "\n");
    const args = [
      "quiz",
      "prog.pl0",
      `--profile=${params.profile}`,
      `--seed=${params.seed}`,
      `--count=${params.count}`,
      "--json",
    ];
    if (params.topic && params.topic !== "all") {
      args.push(`--topic=${params.topic}`);
    }
    const raw = await this.runner.exec(args, { "prog.pl0": normalized }, "");
    if (raw.error) return { ok: false, error: raw.error };
    const trimmed = raw.stdout.trim();
    if (!trimmed.startsWith("{")) {
      return { ok: false, error: raw.stderr.trim() || "无法为当前程序生成自测题" };
    }
    try {
      const payload = JSON.parse(trimmed) as QuizPayload;
      return { ok: true, payload };
    } catch {
      return { ok: false, error: "自测题 JSON 解析失败" };
    }
  }

  async gradeQuiz(params: {
    source: string;
    profile: CompileProfile;
    seed: number;
    count: number;
    topic?: string;
    answers: Record<string, string[]>;
  }): Promise<{ ok: boolean; payload?: GradePayload; error?: string }> {
    const normalized = params.source.replace(/\r\n/g, "\n");
    const args = [
      "quiz",
      "prog.pl0",
      `--profile=${params.profile}`,
      `--seed=${params.seed}`,
      `--count=${params.count}`,
      "--grade=answers.json",
      "--json",
    ];
    if (params.topic && params.topic !== "all") {
      args.push(`--topic=${params.topic}`);
    }
    const raw = await this.runner.exec(
      args,
      { "prog.pl0": normalized, "answers.json": JSON.stringify(params.answers) },
      ""
    );
    if (raw.error) return { ok: false, error: raw.error };
    const trimmed = raw.stdout.trim();
    if (!trimmed.startsWith("{")) {
      return { ok: false, error: raw.stderr.trim() || "判题失败" };
    }
    try {
      const payload = JSON.parse(trimmed) as GradePayload;
      return { ok: true, payload };
    } catch {
      return { ok: false, error: "判题结果 JSON 解析失败" };
    }
  }

  async explainDiagCode(code: number): Promise<DiagExplain | null> {
    if (this.explainCache.has(code)) {
      return this.explainCache.get(code) ?? null;
    }
    const raw = await this.runner.exec(["explain", `E${code}`, "--json"], {}, "");
    if (raw.code === 0 && raw.stdout.trim().startsWith("{")) {
      try {
        const parsed = JSON.parse(raw.stdout) as { diagnostic?: DiagExplain };
        const info = parsed.diagnostic ?? null;
        this.explainCache.set(code, info);
        return info;
      } catch {
        // 忽略解析异常
      }
    }
    this.explainCache.set(code, null);
    return null;
  }
}

/** 将 base64 字符串解码为 Uint8Array（纯浏览器离线使用）。 */
export function decodeBase64(b64: string): Uint8Array {
  const clean = b64.replace(/\s+/g, "");
  const bin = atob(clean);
  const bytes = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) {
    bytes[i] = bin.charCodeAt(i);
  }
  return bytes;
}
