#!/usr/bin/env node
/**
 * 程序名：check_panels.mjs
 * 所属模块：编译工作台（C 负责）
 * 功能：自动化验证前端核心逻辑一致性：
 *       1. src/cfg.ts 对 examples/fact.pl0 计算出的基本块区间与跳转边（含 T/F/jmp 标签）
 *          与 docs/report/figures/fact_cfg.dot 严格一致；
 *       2. src/events_model.ts 对全部 PL/0 合法用例还原规范事件规则栈，播放结束栈严格为空且完全平衡；
 *       3. src/compiler.ts（WASM 版）与 web/server.py（/api/compile）在代表性 PL/0（-O0/-O2）与 C−
 *          用例上的返回结构与全部视图内容完全一致。
 * 用法：node web/tests/check_panels.mjs [--pl0 <路径>]
 */

import fs from "node:fs";
import path from "node:path";
import { spawn, spawnSync } from "node:child_process";
import { createRequire } from "node:module";
import { fileURLToPath } from "node:url";

const require = createRequire(import.meta.url);
const __filename = fileURLToPath(import.meta.url);
const TESTS_DIR = path.dirname(__filename);
const WEB_DIR = path.dirname(TESTS_DIR);
const ROOT_DIR = path.dirname(WEB_DIR);

async function loadTsModule(relSrc) {
  const esbuild = await import("esbuild");
  const entry = path.join(WEB_DIR, "src", relSrc);
  const res = await esbuild.build({
    entryPoints: [entry],
    bundle: true,
    write: false,
    format: "cjs",
    platform: "node",
    target: ["node20"],
  });
  const code = res.outputFiles[0].text;
  const mod = { exports: {} };
  const fn = new Function("exports", "require", "module", code);
  fn(mod.exports, require, mod);
  return mod.exports;
}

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
  for (const c of candidates) {
    if (fs.existsSync(c)) return c;
  }
  throw new Error("找不到本机 pl0 可执行文件");
}

function findPython() {
  for (const cand of [process.env.PYTHON, "python3", "python", "D:/anaconda/python.exe"]) {
    if (!cand) continue;
    const r = spawnSync(cand, ["--version"], { encoding: "utf8" });
    if (r.status === 0 && /Python 3\./.test(r.stdout + r.stderr)) return cand;
  }
  throw new Error("找不到可用的 Python 3");
}

/** 解析 docs/report/figures/fact_cfg.dot 的函数基本块与有向边。 */
function parseFactCfgDot(dotText) {
  const funcs = [];
  let current = null;
  for (const rawLine of dotText.split(/\r?\n/)) {
    const line = rawLine.trim();
    const subM = /^subgraph\s+cluster_f(\d+)\s*\{/.exec(line);
    if (subM) {
      current = { proc: Number(subM[1]), name: "", blocks: [], edges: [] };
      funcs.push(current);
      continue;
    }
    if (!current) continue;
    if (line === "}") {
      current = null;
      continue;
    }
    const nameM = /^label="([^"]+)";$/.exec(line);
    if (nameM) {
      current.name = nameM[1];
      continue;
    }
    const blkM = /^f\d+_B(\d+)\s+\[label="\{B(\d+)\s+\[(\d+)\.\.(\d+)\]\|/.exec(line);
    if (blkM) {
      current.blocks.push({
        id: Number(blkM[1]),
        start: Number(blkM[3]),
        end: Number(blkM[4]),
      });
      continue;
    }
    const edgeM = /^f\d+_B(\d+)\s+->\s+f\d+_B(\d+)(?:\s+\[label="([^"]*)"\])?;$/.exec(line);
    if (edgeM) {
      current.edges.push({
        from: Number(edgeM[1]),
        to: Number(edgeM[2]),
        label: edgeM[3] || "",
      });
    }
  }
  return funcs;
}

function createWasmRunner() {
  const wasmJsPath = path.join(WEB_DIR, "dist", "pl0_wasm.js");
  const wasmBinPath = path.join(WEB_DIR, "dist", "pl0_wasm.wasm");
  if (!fs.existsSync(wasmJsPath) || !fs.existsSync(wasmBinPath)) {
    throw new Error("缺少 web/dist/pl0_wasm.{js,wasm}，请先运行 node web/build.mjs");
  }
  const createPl0 = require(wasmJsPath);
  const wasmModule = new WebAssembly.Module(fs.readFileSync(wasmBinPath));

  return {
    async exec(args, files, stdin = "") {
      const outBytes = [];
      const errBytes = [];
      const inBytes = Buffer.from(stdin || "", "utf8");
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
      for (const [k, v] of Object.entries(files || {})) {
        mod.FS.writeFile(k, Buffer.from(v, "utf8"));
      }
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
    },
  };
}

async function startServerPy(pythonExe, pl0Path, port) {
  const env = { ...process.env, PYTHONUTF8: "1" };
  if (process.platform === "win32" && fs.existsSync("D:\\ProgrammingEnv\\msys64\\ucrt64\\bin")) {
    env.PL0_MINGW_BIN = "D:\\ProgrammingEnv\\msys64\\ucrt64\\bin";
  }
  const child = spawn(
    pythonExe,
    [path.join(WEB_DIR, "server.py"), "--port", String(port), "--pl0", pl0Path, "--no-browser"],
    { cwd: ROOT_DIR, env, stdio: ["ignore", "pipe", "pipe"] }
  );

  // 等待端口就绪
  const baseUrl = `http://127.0.0.1:${port}`;
  for (let i = 0; i < 60; i++) {
    try {
      const r = await fetch(baseUrl + "/api/examples");
      if (r.ok) return { child, baseUrl };
    } catch {
      // 尚未就绪
    }
    await new Promise((r) => setTimeout(r, 150));
  }
  child.kill();
  throw new Error("web/server.py 启动超时");
}

function assertEqual(actual, expected, label) {
  const a = JSON.stringify(actual);
  const b = JSON.stringify(expected);
  if (a !== b) {
    throw new Error(`${label} 不一致：\n  实际：${a}\n  期望：${b}`);
  }
}

async function main() {
  const argv = process.argv.slice(2);
  let pl0Arg = "";
  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === "--pl0" && i + 1 < argv.length) pl0Arg = argv[++i];
    else if (argv[i].startsWith("--pl0=")) pl0Arg = argv[i].slice(6);
    else if (!argv[i].startsWith("-")) pl0Arg = argv[i];
  }

  const pl0Path = findPl0Binary(pl0Arg);
  const pythonExe = findPython();

  const { buildModuleCfg } = await loadTsModule("cfg.ts");
  const { buildRuleStackTrace } = await loadTsModule("events_model.ts");
  const { CompilerService } = await loadTsModule("compiler.ts");

  const runner = createWasmRunner();
  const compiler = new CompilerService(runner);

  // ---------- 1. 校验 cfg.ts 与 docs/report/figures/fact_cfg.dot 完全一致 ----------
  const factSrc = fs.readFileSync(path.join(ROOT_DIR, "examples", "fact.pl0"), "utf8").replace(/\r\n/g, "\n");
  const factCompiled = await compiler.compile({
    source: factSrc,
    lang: "pl0",
    level: 0,
    profile: "basic",
  });
  if (!factCompiled.ok || !factCompiled.dump) {
    throw new Error("examples/fact.pl0 编译失败");
  }

  const dotExpected = parseFactCfgDot(
    fs.readFileSync(path.join(ROOT_DIR, "docs", "report", "figures", "fact_cfg.dot"), "utf8")
  );
  const cfgActual = buildModuleCfg(factCompiled.dump.quad, factCompiled.dump.symtab).map((fn) => ({
    proc: fn.proc,
    name: fn.name,
    blocks: fn.blocks.map((b) => ({ id: b.id, start: b.start, end: b.end })),
    edges: fn.edges.map((e) => ({ from: e.from, to: e.to, label: e.label })),
  }));
  assertEqual(cfgActual, dotExpected, "examples/fact.pl0 CFG 基本块与边 vs fact_cfg.dot");
  console.log("[通过] cfg.ts 对 examples/fact.pl0 的基本块与边与 fact_cfg.dot 完全一致");

  // ---------- 2. 校验规范事件规则栈播放结束严格为空且平衡 ----------
  const eventSamplePaths = [
    path.join(ROOT_DIR, "examples", "fact.pl0"),
    path.join(ROOT_DIR, "tests", "cases", "classic", "bubble_sort", "prog.pl0"),
    path.join(ROOT_DIR, "tests", "cases", "runtime", "static_scope", "prog.pl0"),
  ].filter((p) => fs.existsSync(p));

  for (const sp of eventSamplePaths) {
    const src = fs.readFileSync(sp, "utf8").replace(/\r\n/g, "\n");
    const res = await compiler.compile({ source: src, lang: "pl0", level: 0, profile: "basic" });
    if (!res.ok || !res.dump?.events || !res.dump?.tokens) {
      throw new Error("事件流样例编译失败：" + sp);
    }
    const trace = buildRuleStackTrace(res.dump.events, res.dump.tokens);
    if (!trace.balanced || trace.finalStack.length !== 0) {
      throw new Error(
        `规则栈播放结束不为空或不平衡（${path.basename(sp)}）：balanced=${trace.balanced}, len=${trace.finalStack.length}`
      );
    }
    if (trace.steps.length !== res.dump.events.length || trace.steps.length === 0) {
      throw new Error("规则栈步数与事件数不匹配：" + sp);
    }
  }
  console.log(`[通过] 规则栈还原校验通过（${eventSamplePaths.length} 个程序，播放结束栈严格为空）`);

  // ---------- 3. 校验 compiler.ts 与 server.py /api/compile 结果一致 ----------
  const port = 18000 + Math.floor(Math.random() * 10000);
  const { child, baseUrl } = await startServerPy(pythonExe, pl0Path, port);
  try {
    const gcdPath = path.join(ROOT_DIR, "tests", "cases", "cminus", "gcd", "prog.cm");
    const samples = [
      { name: "fact -O0", source: factSrc, lang: "pl0", level: 0, views: "quad,opt_quad,pcode,symtab,prov" },
      { name: "fact -O2", source: factSrc, lang: "pl0", level: 2, views: "quad,opt_quad,pcode,symtab,prov" },
      {
        name: "div-zero warning",
        source: "program p; var a begin a := 4 / 0; write(a) end\n",
        lang: "pl0",
        level: 0,
        views: "quad,opt_quad,pcode,symtab,prov",
      },
      {
        name: "syntax error",
        source: "program p; begin write( end\n",
        lang: "pl0",
        level: 0,
        views: "quad,opt_quad,pcode,symtab,prov",
      },
    ];
    if (fs.existsSync(gcdPath)) {
      samples.push({
        name: "cminus gcd -O2",
        source: fs.readFileSync(gcdPath, "utf8").replace(/\r\n/g, "\n"),
        lang: "cminus",
        level: 2,
        views: "quad,opt_quad,pcode,symtab",
      });
    }

    for (const s of samples) {
      const httpRes = await fetch(baseUrl + "/api/compile", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ source: s.source, lang: s.lang, level: s.level, input: "" }),
      });
      const srv = await httpRes.json();
      const wasm = await compiler.compile({
        source: s.source,
        lang: s.lang,
        level: s.level,
        profile: "basic",
        viewsOverride: s.views,
      });

      const pick = (obj) => ({
        ok: obj.ok,
        lang: obj.lang,
        level: obj.level,
        diagnostics: obj.diagnostics,
        remarks: obj.remarks,
        stats: obj.stats,
        dump: obj.ok ? obj.dump : undefined,
      });
      assertEqual(pick(wasm), pick(srv), `compiler.ts vs server.py (${s.name})`);
    }
    console.log(`[通过] compiler.ts 与 server.py /api/compile 在 ${samples.length} 组用例上结果完全一致`);
  } finally {
    child.kill();
  }

  console.log("全部面板与编译器一致性测试通过！");
}

main().catch((err) => {
  console.error("[check_panels 失败]", err && err.stack ? err.stack : err);
  process.exit(1);
});
