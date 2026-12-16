#!/usr/bin/env node
/**
 * 程序名：check_wasm.mjs
 * 所属模块：编译工作台（C 负责）
 * 功能：对拍本机 pl0 可执行文件与 Emscripten 编译的 WebAssembly 版本（web/dist/pl0_wasm.{js,wasm}）：
 *       - 遍历 examples/fact.pl0 与 tests/cases 下全部用例（含 PL/0、C− 与编译错误用例）；
 *       - 对比 dump（basic、advanced）与 run（-O0、-O2）；
 *       - 断言退出码、stdout、stderr（统一 LF）逐字节 100% 一致；
 *       - 验证 WebAssembly.Module 只编译一次、每条命令独立实例无状态污染。
 * 用法：node web/tests/check_wasm.mjs [--pl0 <路径>]
 */

import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { createRequire } from "node:module";
import { fileURLToPath } from "node:url";

const require = createRequire(import.meta.url);
const __filename = fileURLToPath(import.meta.url);
const TESTS_DIR = path.dirname(__filename);
const WEB_DIR = path.dirname(TESTS_DIR);
const ROOT_DIR = path.dirname(WEB_DIR);

function findPl0Binary(explicit) {
  if (explicit) return path.resolve(explicit);
  const candidates = [
    path.join(ROOT_DIR, "build", "bin", "pl0.exe"),
    path.join(ROOT_DIR, "build", "bin", "pl0"),
  ];
  const buildRoot = path.join(ROOT_DIR, "build");
  if (fs.existsSync(buildRoot)) {
    for (const sub of fs.readdirSync(buildRoot)) {
      candidates.push(path.join(buildRoot, sub, "bin", "pl0.exe"));
      candidates.push(path.join(buildRoot, sub, "bin", "pl0"));
    }
  }
  let best = "";
  let bestTime = -1;
  for (const c of candidates) {
    if (fs.existsSync(c)) {
      const m = fs.statSync(c).mtimeMs;
      if (m > bestTime) {
        bestTime = m;
        best = c;
      }
    }
  }
  if (!best) throw new Error("找不到本机 pl0 可执行文件，请先编译或用 --pl0 指定路径");
  return best;
}

let cachedEnv = null;
function nativeEnv(pl0) {
  if (cachedEnv) return cachedEnv;
  let env = { ...process.env };
  const ok = spawnSync(pl0, ["version"], { env, timeout: 15000 }).status === 0;
  if (!ok && process.platform === "win32") {
    const dirs = [];
    if (process.env.PL0_MINGW_BIN) dirs.push(process.env.PL0_MINGW_BIN);
    dirs.push("C:\\msys64\\ucrt64\\bin", "D:\\ProgrammingEnv\\msys64\\ucrt64\\bin");
    for (const dir of dirs) {
      if (!fs.existsSync(dir)) continue;
      const fixed = { ...env };
      const key = fixed.Path !== undefined ? "Path" : "PATH";
      fixed[key] = dir + ";" + (fixed[key] || "");
      if (spawnSync(pl0, ["version"], { env: fixed, timeout: 15000 }).status === 0) {
        env = fixed;
        break;
      }
    }
  }
  cachedEnv = env;
  return env;
}

function walkCases(dir, out = []) {
  for (const name of fs.readdirSync(dir).sort()) {
    const full = path.join(dir, name);
    const st = fs.statSync(full);
    if (st.isDirectory()) walkCases(full, out);
    else if (name === "meta.json") out.push(full);
  }
  return out;
}

function collectCases() {
  const list = [];
  const fact = path.join(ROOT_DIR, "examples", "fact.pl0");
  if (fs.existsSync(fact)) {
    list.push({
      name: "examples/fact.pl0",
      sourcePath: fact,
      lang: "pl0",
      expect: "run",
      input: "5\n",
    });
  }
  const casesDir = path.join(ROOT_DIR, "tests", "cases");
  for (const metaPath of walkCases(casesDir)) {
    let meta;
    try {
      meta = JSON.parse(fs.readFileSync(metaPath, "utf8"));
    } catch {
      continue;
    }
    if (meta.status !== "active") continue;
    const srcPath = path.join(path.dirname(metaPath), meta.source || "prog.pl0");
    if (!fs.existsSync(srcPath)) continue;
    const runs = meta.runs || [];
    const input = runs.length ? String(runs[0].input || "") : "";
    const normalizedInput = input
      .split(/[\s,]+/)
      .filter(Boolean)
      .join("\n") + (input.trim() ? "\n" : "");
    list.push({
      name: path.relative(casesDir, path.dirname(metaPath)).split(path.sep).join("/"),
      sourcePath: srcPath,
      lang: meta.lang || (srcPath.endsWith(".cm") ? "cminus" : "pl0"),
      expect: meta.expect || "run",
      input: normalizedInput,
    });
  }
  return list;
}

function normLf(bufOrStr) {
  return bufOrStr.toString("utf8").replace(/\r\n/g, "\n");
}

async function main() {
  const argv = process.argv.slice(2);
  let pl0Arg = "";
  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === "--pl0" && i + 1 < argv.length) pl0Arg = argv[++i];
    else if (argv[i].startsWith("--pl0=")) pl0Arg = argv[i].slice(6);
    else if (!argv[i].startsWith("-")) pl0Arg = argv[i];
  }

  const pl0 = findPl0Binary(pl0Arg);
  const wasmJsPath = path.join(WEB_DIR, "dist", "pl0_wasm.js");
  const wasmBinPath = path.join(WEB_DIR, "dist", "pl0_wasm.wasm");
  if (!fs.existsSync(wasmJsPath) || !fs.existsSync(wasmBinPath)) {
    throw new Error("缺少 web/dist/pl0_wasm.{js,wasm}，请先运行 node web/build.mjs");
  }

  const createPl0 = require(wasmJsPath);
  const wasmModule = new WebAssembly.Module(fs.readFileSync(wasmBinPath));

  async function runWasm(args, fileName, srcBytes, stdinStr) {
    const outBytes = [];
    const errBytes = [];
    const inBytes = Buffer.from(stdinStr, "utf8");
    let pos = 0;
    const mod = await createPl0({
      instantiateWasm(imports, cb) {
        const inst = new WebAssembly.Instance(wasmModule, imports);
        cb(inst, wasmModule);
        return inst.exports;
      },
      preRun: [
        (m) => {
          m.FS.init(
            () => (pos < inBytes.length ? inBytes[pos++] : null),
            (c) => {
              if (c !== null) outBytes.push(c & 0xff);
            },
            (c) => {
              if (c !== null) errBytes.push(c & 0xff);
            }
          );
        },
      ],
      noInitialRun: true,
      print: () => {},
      printErr: () => {},
    });
    mod.FS.writeFile(fileName, srcBytes);
    let code = 0;
    try {
      const r = mod.callMain(args);
      code = typeof r === "number" ? r : 0;
    } catch (err) {
      if (err && err.name === "ExitStatus") code = Number(err.status ?? 1);
      else throw err;
    }
    return {
      code,
      stdout: Buffer.from(outBytes).toString("utf8").replace(/\r\n/g, "\n"),
      stderr: Buffer.from(errBytes).toString("utf8").replace(/\r\n/g, "\n"),
    };
  }

  const env = nativeEnv(pl0);
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "pl0-wasm-cmp-"));
  const cases = collectCases();

  const basicViews =
    "tokens,events,parse_tree,ast,symtab,xref,quad,opt_quad,backpatch,pcode,prov";
  const advViews =
    "annotated_tree,attribute_graph,backpatch_bottom_up,reductions,bottom_up_equal";
  const cminusViews = "quad,opt_quad,pcode,symtab";

  let totalCmds = 0;
  let diffs = 0;
  const t0 = Date.now();

  try {
    for (const item of cases) {
      const isCm = item.lang === "cminus";
      const fileName = isCm ? "prog.cm" : "prog.pl0";
      const srcStr = fs.readFileSync(item.sourcePath, "utf8").replace(/\r\n/g, "\n");
      const srcBytes = Buffer.from(srcStr, "utf8");
      const tmpFile = path.join(tmpDir, fileName);
      fs.writeFileSync(tmpFile, srcBytes);

      const cmds = [];
      if (isCm) {
        cmds.push(["dump", fileName, "-O2", "--remarks", `--what=${cminusViews}`, "--json"]);
      } else {
        cmds.push(["dump", fileName, "-O2", "--remarks", `--what=${basicViews}`, "--json"]);
        cmds.push(["dump", fileName, "--profile=advanced", `--what=${advViews}`, "--json"]);
      }
      cmds.push(["run", fileName, "-O0", "--json"]);
      cmds.push(["run", fileName, "-O2", "--json"]);

      for (const args of cmds) {
        totalCmds++;
        const isRun = args[0] === "run";
        const stdinStr = isRun ? item.input : "";
        const nat = spawnSync(pl0, args, {
          cwd: tmpDir,
          env,
          input: stdinStr,
          maxBuffer: 128 * 1024 * 1024,
          timeout: 60000,
        });
        const natOut = normLf(nat.stdout || "");
        const natErr = normLf(nat.stderr || "");
        const wasmRes = await runWasm(args, fileName, srcBytes, stdinStr);

        if (nat.status !== wasmRes.code || natOut !== wasmRes.stdout || natErr !== wasmRes.stderr) {
          diffs++;
          if (diffs <= 10) {
            console.error(
              `[不一致] ${item.name} :: ${args.join(" ")}\n` +
                `  exit: native=${nat.status} wasm=${wasmRes.code}\n` +
                `  stdout len: native=${natOut.length} wasm=${wasmRes.stdout.length}\n` +
                `  stderr len: native=${natErr.length} wasm=${wasmRes.stderr.length}`
            );
            if (natErr !== wasmRes.stderr) {
              console.error(`  native stderr: ${natErr.slice(0, 200)}`);
              console.error(`  wasm   stderr: ${wasmRes.stderr.slice(0, 200)}`);
            }
          }
        }
      }
    }
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }

  const elapsed = ((Date.now() - t0) / 1000).toFixed(1);
  console.log(
    `WASM 逐字节全量对拍完成：${cases.length} 个用例、${totalCmds} 条命令，耗时 ${elapsed}s，一致 ${totalCmds - diffs}，不一致 ${diffs}`
  );
  if (diffs > 0) process.exit(1);
}

main().catch((err) => {
  console.error("[check_wasm 失败]", err && err.stack ? err.stack : err);
  process.exit(1);
});
