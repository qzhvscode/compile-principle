#!/usr/bin/env node
/**
 * 程序名：build.mjs
 * 所属模块：编译工作台（C 负责）
 * 功能：PL/0 Lens 纯浏览器离线工作台的唯一构建入口：
 *       1. 调用 Emscripten (em++) 将现有 C++20 编译器整体编译为 WebAssembly（零 C++ 包装）；
 *       2. 收集 examples/fact.pl0 与 tests/cases 下的运行/错误示例程序；
 *       3. 用 esbuild 将 Monaco Worker、编译器 Worker 与 TypeScript 主程序打成 IIFE；
 *       4. 将所有 JS、CSS、WASM（base64）、字体与示例全部内联为离线单文件
 *          web/dist/pl0-workbench.html（支持 file:// 双击离线运行，零网络请求）。
 * 用法：node web/build.mjs [--emsdk <路径>] [--clean] [--skip-wasm] [--wasm-only]
 */

import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { spawn } from "node:child_process";
import { fileURLToPath } from "node:url";

const __filename = fileURLToPath(import.meta.url);
const WEB_DIR = path.dirname(__filename);
const ROOT_DIR = path.resolve(WEB_DIR, "..");
const DIST_DIR = path.join(WEB_DIR, "dist");
const OBJ_DIR = path.join(DIST_DIR, "obj");

function parseArgs(argv) {
  const opts = {
    emsdk: "",
    clean: false,
    skipWasm: false,
    wasmOnly: false,
    jobs: Math.max(1, Math.min(os.cpus().length || 4, 8)),
  };
  for (let i = 0; i < argv.length; i++) {
    const arg = argv[i];
    if (arg === "--clean") opts.clean = true;
    else if (arg === "--skip-wasm") opts.skipWasm = true;
    else if (arg === "--wasm-only") opts.wasmOnly = true;
    else if (arg === "--emsdk" && i + 1 < argv.length) opts.emsdk = argv[++i];
    else if (arg.startsWith("--emsdk=")) opts.emsdk = arg.slice(8);
    else if (arg.startsWith("--jobs=")) opts.jobs = Math.max(1, Number(arg.slice(7)) || 4);
    else throw new Error("未知参数：" + arg);
  }
  return opts;
}

function readPl0Version() {
  const cmake = fs.readFileSync(path.join(ROOT_DIR, "CMakeLists.txt"), "utf8");
  const m = /project\s*\([\s\S]*?VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)/i.exec(cmake);
  if (!m) throw new Error("无法从根 CMakeLists.txt 读取 PL0_VERSION");
  return m[1];
}

function walkFiles(dir, predicate, out = []) {
  if (!fs.existsSync(dir)) return out;
  for (const name of fs.readdirSync(dir).sort()) {
    const full = path.join(dir, name);
    const stat = fs.statSync(full);
    if (stat.isDirectory()) walkFiles(full, predicate, out);
    else if (predicate(full, name)) out.push(full);
  }
  return out;
}

function resolveEmscripten(emsdkArg) {
  const candidates = [];
  if (emsdkArg) candidates.push(path.resolve(emsdkArg));
  if (process.env.EMSDK) candidates.push(path.resolve(process.env.EMSDK));
  const localReview = path.resolve(ROOT_DIR, "..", ".review", "emsdk");
  if (fs.existsSync(localReview)) candidates.push(localReview);

  for (const dir of candidates) {
    const emxxPy = path.join(dir, "upstream", "emscripten", "em++.py");
    const emConfig = path.join(dir, ".emscripten");
    if (!fs.existsSync(emxxPy)) continue;

    // 尝试从 .emscripten 配置或环境变量里找 Python
    let pythonExe = process.env.EMSDK_PYTHON || "";
    if (!pythonExe && fs.existsSync(emConfig)) {
      const cfgText = fs.readFileSync(emConfig, "utf8");
      const m = /PYTHON\s*=\s*['"]([^'"]+)['"]/.exec(cfgText);
      if (m) {
        const resolved = m[1].replace(/\$CFGDIR/g, dir).replace(/\$\{CFGDIR\}/g, dir);
        if (fs.existsSync(resolved)) pythonExe = resolved;
      }
    }
    if (!pythonExe) {
      pythonExe = process.platform === "win32" ? "python" : "python3";
    }
    const env = { ...process.env };
    if (fs.existsSync(emConfig)) env.EM_CONFIG = emConfig;
    env.EMSDK = dir;
    env.EMSDK_PYTHON = pythonExe;
    return {
      command: pythonExe,
      prefixArgs: [emxxPy],
      env,
      label: `${pythonExe} ${emxxPy}`,
    };
  }

  // 回退到 PATH 里的 em++
  const emxx = process.platform === "win32" ? "em++.bat" : "em++";
  return {
    command: emxx,
    prefixArgs: [],
    env: { ...process.env },
    label: emxx,
  };
}

function runProcess(command, args, options) {
  return new Promise((resolve, reject) => {
    const child = spawn(command, args, {
      cwd: options.cwd || ROOT_DIR,
      env: options.env || process.env,
      stdio: ["ignore", "pipe", "pipe"],
      windowsHide: true,
    });
    let stdout = "";
    let stderr = "";
    child.stdout.on("data", (chunk) => {
      stdout += chunk.toString("utf8");
    });
    child.stderr.on("data", (chunk) => {
      stderr += chunk.toString("utf8");
    });
    child.on("error", (err) => reject(err));
    child.on("close", (code) => {
      if (code === 0) resolve({ stdout, stderr });
      else reject(new Error(`命令失败（退出码 ${code}）：${command} ${args.join(" ")}\n${stderr || stdout}`));
    });
  });
}

async function compileWasm(opts) {
  const jsOut = path.join(DIST_DIR, "pl0_wasm.js");
  const wasmOut = path.join(DIST_DIR, "pl0_wasm.wasm");
  if (opts.skipWasm && fs.existsSync(jsOut) && fs.existsSync(wasmOut)) {
    console.log("[wasm] 跳过编译（复用已有 dist/pl0_wasm.{js,wasm}）");
    return;
  }

  const em = resolveEmscripten(opts.emsdk);
  const verInfo = await runProcess(em.command, [...em.prefixArgs, "--version"], { env: em.env });
  console.log("[wasm] 工具链：" + verInfo.stdout.split(/\r?\n/)[0].trim());

  const version = readPl0Version();
  const cppFiles = walkFiles(path.join(ROOT_DIR, "src"), (full) => full.endsWith(".cpp"));
  const headerFiles = [
    ...walkFiles(path.join(ROOT_DIR, "include"), (full) => /\.(hpp|h|inc)$/.test(full)),
    ...walkFiles(path.join(ROOT_DIR, "src"), (full) => /\.(hpp|h|inc)$/.test(full)),
  ];
  let latestHeaderMtime = 0;
  for (const h of headerFiles) {
    const m = fs.statSync(h).mtimeMs;
    if (m > latestHeaderMtime) latestHeaderMtime = m;
  }

  fs.mkdirSync(OBJ_DIR, { recursive: true });
  const versionMacro = `-DPL0_VERSION="${version}"`;
  const compileFlags = [
    "-std=c++20",
    "-O2",
    "-fwasm-exceptions",
    "-Iinclude",
    versionMacro,
  ];

  const tasks = [];
  const objFiles = [];
  for (const cpp of cppFiles) {
    const rel = path.relative(ROOT_DIR, cpp).split(path.sep).join("/");
    const objName = rel.replace(/\//g, "_") + ".o";
    const objPath = path.join(OBJ_DIR, objName);
    objFiles.push(objPath);

    const srcMtime = Math.max(fs.statSync(cpp).mtimeMs, latestHeaderMtime);
    const needBuild = !fs.existsSync(objPath) || fs.statSync(objPath).mtimeMs < srcMtime;
    if (needBuild) tasks.push({ rel, objPath });
  }

  const t0 = Date.now();
  if (tasks.length > 0) {
    console.log(`[wasm] 编译 ${tasks.length}/${cppFiles.length} 个 C++ 源文件（并发 ${opts.jobs}）...`);
    let cursor = 0;
    let doneCount = 0;
    const workers = [];
    for (let w = 0; w < Math.min(opts.jobs, tasks.length); w++) {
      workers.push(
        (async () => {
          while (true) {
            const idx = cursor++;
            if (idx >= tasks.length) break;
            const item = tasks[idx];
            await runProcess(
              em.command,
              [...em.prefixArgs, ...compileFlags, "-c", item.rel, "-o", item.objPath],
              { cwd: ROOT_DIR, env: em.env }
            );
            doneCount++;
            if (doneCount % 15 === 0 || doneCount === tasks.length) {
              console.log(`[wasm] 已编译 ${doneCount}/${tasks.length}`);
            }
          }
        })()
      );
    }
    await Promise.all(workers);
  } else {
    console.log(`[wasm] 全部 ${cppFiles.length} 个对象文件均为最新`);
  }

  const latestObjMtime = objFiles.reduce((acc, f) => Math.max(acc, fs.statSync(f).mtimeMs), 0);
  const needLink =
    !fs.existsSync(jsOut) ||
    !fs.existsSync(wasmOut) ||
    fs.statSync(wasmOut).mtimeMs < latestObjMtime ||
    fs.statSync(jsOut).mtimeMs < latestObjMtime;

  if (needLink) {
    console.log("[wasm] 链接 pl0_wasm.js 与 pl0_wasm.wasm...");
    const linkFlags = [
      "-O2",
      "-fwasm-exceptions",
      ...objFiles,
      "-o",
      jsOut,
      "-sMODULARIZE=1",
      "-sEXPORT_NAME=createPl0",
      "-sINVOKE_RUN=0",
      "-sEXIT_RUNTIME=1",
      "-sALLOW_MEMORY_GROWTH=1",
      "-sSTACK_SIZE=8MB",
      "-sEXPORTED_RUNTIME_METHODS=callMain,FS",
      "-sENVIRONMENT=web,worker,node",
    ];
    await runProcess(em.command, [...em.prefixArgs, ...linkFlags], { cwd: ROOT_DIR, env: em.env });
  }

  const wasmSize = fs.statSync(wasmOut).size;
  const jsSize = fs.statSync(jsOut).size;
  console.log(
    `[wasm] 完成（${((Date.now() - t0) / 1000).toFixed(1)}s）：pl0_wasm.wasm ${(wasmSize / 1024).toFixed(1)} KB，pl0_wasm.js ${(jsSize / 1024).toFixed(1)} KB`
  );
}

function collectExamples() {
  const examples = [];
  const factPath = path.join(ROOT_DIR, "examples", "fact.pl0");
  if (fs.existsSync(factPath)) {
    examples.push({
      group: "贯穿例",
      name: "fact",
      title: "阶乘（报告贯穿例）",
      lang: "pl0",
      level: 0,
      input: "5",
      expect: "run",
      source: fs.readFileSync(factPath, "utf8").replace(/\r\n/g, "\n"),
    });
  }

  const casesDir = path.join(ROOT_DIR, "tests", "cases");
  const metas = walkFiles(casesDir, (_full, name) => name === "meta.json");
  const compileErrors = [];

  for (const metaPath of metas) {
    let meta;
    try {
      meta = JSON.parse(fs.readFileSync(metaPath, "utf8"));
    } catch {
      continue;
    }
    if (meta.status !== "active") continue;
    const expect = meta.expect || "run";
    const lang = meta.lang || "pl0";
    const srcName = meta.source || "prog.pl0";
    const srcPath = path.join(path.dirname(metaPath), srcName);
    if (!fs.existsSync(srcPath)) continue;

    let level = 0;
    for (const arg of meta.args || []) {
      if (arg === "-O1") level = 1;
      else if (arg === "-O2") level = 2;
    }
    const runs = meta.runs || [];
    const firstInput = runs.length ? String(runs[0].input || "").trim() : "";
    const caseDir = path.dirname(metaPath);
    const relGroup = path.relative(casesDir, path.dirname(caseDir)).split(path.sep).join("/");
    const item = {
      group: expect === "run" || expect === "runtime-error" ? relGroup : "compile-errors",
      name: path.basename(caseDir),
      title: meta.title || path.basename(caseDir),
      lang,
      level,
      input: firstInput,
      expect,
      source: fs.readFileSync(srcPath, "utf8").replace(/\r\n/g, "\n"),
    };
    if (expect === "run" || expect === "runtime-error") examples.push(item);
    else compileErrors.push(item);
  }

  const all = [...examples, ...compileErrors];
  fs.writeFileSync(path.join(DIST_DIR, "examples.json"), JSON.stringify(all), "utf8");
  console.log(`[examples] 收集 ${examples.length} 个运行用例 + ${compileErrors.length} 个编译错误用例`);
  return all;
}

async function bundleWorkbench() {
  const esbuild = await import("esbuild");
  const wasmBytes = fs.readFileSync(path.join(DIST_DIR, "pl0_wasm.wasm"));
  fs.writeFileSync(path.join(DIST_DIR, "wasm_b64.txt"), wasmBytes.toString("base64"), "utf8");

  const noticesPath = path.join(WEB_DIR, "THIRD_PARTY_NOTICES.txt");
  const noticesText = fs.existsSync(noticesPath)
    ? fs.readFileSync(noticesPath, "utf8")
    : "Monaco Editor (MIT License)";
  fs.writeFileSync(path.join(DIST_DIR, "notices.txt"), noticesText, "utf8");

  console.log("[bundle] 打包 Monaco Worker...");
  await esbuild.build({
    entryPoints: [path.join(WEB_DIR, "src", "monaco_worker.ts")],
    bundle: true,
    minify: true,
    format: "iife",
    target: ["es2022"],
    outfile: path.join(DIST_DIR, "monaco_worker.txt"),
    logLevel: "warning",
  });

  console.log("[bundle] 打包编译器 Worker...");
  const stubNodeBuiltinsPlugin = {
    name: "stub-node-builtins",
    setup(build) {
      build.onResolve({ filter: /^(node:)?(fs|path|crypto|module|url)$/ }, (args) => ({
        path: args.path,
        namespace: "node-stub",
      }));
      build.onLoad({ filter: /.*/, namespace: "node-stub" }, () => ({
        contents: "module.exports = {};",
        loader: "js",
      }));
    },
  };
  await esbuild.build({
    entryPoints: [path.join(WEB_DIR, "src", "worker.ts")],
    bundle: true,
    minify: true,
    format: "iife",
    target: ["es2022"],
    plugins: [stubNodeBuiltinsPlugin],
    outfile: path.join(DIST_DIR, "compiler_worker.txt"),
    logLevel: "warning",
  });

  console.log("[bundle] 打包主工作台应用...");
  await esbuild.build({
    entryPoints: [path.join(WEB_DIR, "src", "main.ts")],
    bundle: true,
    minify: true,
    format: "iife",
    target: ["es2022"],
    loader: {
      ".ttf": "dataurl",
      ".woff": "dataurl",
      ".woff2": "dataurl",
      ".txt": "text",
      ".json": "json",
    },
    outfile: path.join(DIST_DIR, "app.js"),
    logLevel: "warning",
  });

  const rawJs = fs.readFileSync(path.join(DIST_DIR, "app.js"), "utf8");
  const rawCss = fs.existsSync(path.join(DIST_DIR, "app.css"))
    ? fs.readFileSync(path.join(DIST_DIR, "app.css"), "utf8")
    : "";

  // 严格转义内联脚本和样式中的闭合标签，防止浏览器提前截断
  const safeJs = rawJs.replace(/<\/script/gi, "<\\/script");
  const safeCss = rawCss.replace(/<\/style/gi, "<\\/style");

  const html = [
    "<!DOCTYPE html>",
    '<html lang="zh-CN">',
    "<head>",
    '<meta charset="utf-8">',
    '<meta name="viewport" content="width=device-width, initial-scale=1">',
    "<title>PL/0 Lens 离线编译工作台</title>",
    "<style>",
    safeCss,
    "</style>",
    "</head>",
    "<body>",
    '<div id="app"></div>',
    "<script>",
    safeJs,
    "</script>",
    "</body>",
    "</html>",
    "",
  ].join("\n");

  const htmlOut = path.join(DIST_DIR, "pl0-workbench.html");
  fs.writeFileSync(htmlOut, html, "utf8");
  const sizeMb = (fs.statSync(htmlOut).size / (1024 * 1024)).toFixed(2);
  console.log(`[bundle] 已生成离线单文件：${htmlOut}（${sizeMb} MB）`);
}

async function main() {
  const opts = parseArgs(process.argv.slice(2));
  if (opts.clean && fs.existsSync(DIST_DIR)) {
    fs.rmSync(DIST_DIR, { recursive: true, force: true });
  }
  fs.mkdirSync(DIST_DIR, { recursive: true });

  await compileWasm(opts);
  if (opts.wasmOnly) return;

  collectExamples();
  await bundleWorkbench();
}

main().catch((err) => {
  console.error("[build 失败]", err && err.stack ? err.stack : err);
  process.exit(1);
});
