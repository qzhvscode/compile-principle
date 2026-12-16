/**
 * 程序名：worker.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：WebAssembly 编译器 Worker。
 *       - WebAssembly.Module 只编译一次并常驻内存；
 *       - 每条 pl0 命令创建一个全新的 Emscripten 实例，彻底隔离全局静态状态；
 *       - 通过 FS.init 按字节收集 stdout/stderr，命令结束后统一做 UTF-8 解码；
 *       - 兼容 callMain 返回退出码与抛出 ExitStatus；
 *       - 捕获 RangeError 并转换为友好中文提示「程序嵌套太深」。
 */

import createPl0 from "../dist/pl0_wasm.js";

interface InitMsg {
  type: "init";
  wasmBytes: ArrayBuffer;
}

interface ExecMsg {
  type: "exec";
  id: number;
  args: string[];
  files: Record<string, string>;
  stdin?: string;
}

type WorkerInMsg = InitMsg | ExecMsg;

const utf8Encoder = new TextEncoder();
const utf8Decoder = new TextDecoder("utf-8", { fatal: false });

let compiledModule: WebAssembly.Module | null = null;

async function runPl0Command(
  args: string[],
  files: Record<string, string>,
  stdinText: string
): Promise<{ code: number; stdout: string; stderr: string; error?: string }> {
  if (!compiledModule) {
    throw new Error("编译器 WebAssembly 模块尚未初始化");
  }
  const mod = compiledModule;
  const stdinBytes = utf8Encoder.encode(stdinText || "");
  let stdinPos = 0;
  const stdoutBytes: number[] = [];
  const stderrBytes: number[] = [];

  const instanceModule = await createPl0({
    instantiateWasm(
      imports: WebAssembly.Imports,
      successCallback: (inst: WebAssembly.Instance, m: WebAssembly.Module) => void
    ) {
      const inst = new WebAssembly.Instance(mod, imports);
      successCallback(inst, mod);
      return inst.exports;
    },
    preRun: [
      (m: { FS: { init: (i: () => number | null, o: (c: number | null) => void, e: (c: number | null) => void) => void } }) => {
        m.FS.init(
          () => (stdinPos < stdinBytes.length ? stdinBytes[stdinPos++] : null),
          (ch: number | null) => {
            if (ch !== null) stdoutBytes.push(ch & 0xff);
          },
          (ch: number | null) => {
            if (ch !== null) stderrBytes.push(ch & 0xff);
          }
        );
      },
    ],
    noInitialRun: true,
    print: () => {},
    printErr: () => {},
  });

  for (const [filePath, content] of Object.entries(files)) {
    instanceModule.FS.writeFile(filePath, utf8Encoder.encode(content));
  }

  let code = 0;
  let extraError: string | undefined;
  try {
    const ret = instanceModule.callMain(args);
    code = typeof ret === "number" ? ret : 0;
  } catch (err: unknown) {
    if (err && typeof err === "object" && (err as { name?: string }).name === "ExitStatus") {
      code = Number((err as { status?: number }).status ?? 1);
    } else if (err instanceof RangeError) {
      code = 1;
      extraError = "程序嵌套太深";
    } else {
      const msg = err instanceof Error ? err.message : String(err);
      if (/Maximum call stack|call stack size|stack overflow/i.test(msg)) {
        code = 1;
        extraError = "程序嵌套太深";
      } else {
        code = 1;
        extraError = msg || "编译器执行异常";
      }
    }
  }

  const stdout = utf8Decoder.decode(new Uint8Array(stdoutBytes));
  const stderr = utf8Decoder.decode(new Uint8Array(stderrBytes));
  return { code, stdout, stderr, error: extraError };
}

self.onmessage = async (ev: MessageEvent<WorkerInMsg>) => {
  const msg = ev.data;
  if (msg.type === "init") {
    try {
      compiledModule = new WebAssembly.Module(msg.wasmBytes);
      self.postMessage({ type: "ready" });
    } catch (err: unknown) {
      self.postMessage({
        type: "init-error",
        error: err instanceof Error ? err.message : String(err),
      });
    }
    return;
  }

  if (msg.type === "exec") {
    try {
      const res = await runPl0Command(msg.args, msg.files || {}, msg.stdin || "");
      self.postMessage({ type: "result", id: msg.id, ...res });
    } catch (err: unknown) {
      const text =
        err instanceof RangeError
          ? "程序嵌套太深"
          : err instanceof Error
            ? err.message
            : String(err);
      self.postMessage({
        type: "result",
        id: msg.id,
        code: 1,
        stdout: "",
        stderr: "",
        error: text,
      });
    }
  }
};
