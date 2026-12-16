#!/usr/bin/env node
/**
 * 程序名：check_panels.mjs
 * 所属模块：编译工作台（C 负责）
 * 功能：自动化验证前端核心逻辑一致性：
 *       1. src/cfg.ts 对 examples/fact.pl0 计算出的基本块区间、跳转边（含 T/F/jmp 标签）
 *          与 docs/report/figures/fact_cfg.dot 严格一致，并验证跨层边标记（如 B2 -> B4）；
 *       2. src/events_model.ts 对 examples/fact.pl0 及 tests/cases 下全部可编译 PL/0 程序
 *          还原规范事件规则栈，不得静默跳过缺失文件，且全部程序规则栈平衡并以空栈结束；
 *       3. src/panels/quiz.ts 导出的答案归一化纯函数对 examples/fact.pl0 全部 9 种题型分组
 *          （覆盖 11 种题型与 single/multiple/integer/sequence/text 5 种作答形态）提交给
 *          pl0 quiz --grade 判题，断言 100% 判对；
 *       4. src/compiler.ts（WASM 版）与 web/server.py（/api/compile）在代表性 PL/0（-O0/-O2）
 *          与 C− 用例上的返回结构与全部视图内容完全一致。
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

function walkMetaFiles(dir, out = []) {
  for (const name of fs.readdirSync(dir).sort()) {
    const full = path.join(dir, name);
    const st = fs.statSync(full);
    if (st.isDirectory()) walkMetaFiles(full, out);
    else if (name === "meta.json") out.push(full);
  }
  return out;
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

/** 模拟用户在工作台界面中的输入方式，再交给 normalizeQuizAnswerForGrade 处理。 */
function simulateUiInput(form, expectedAnswer) {
  if (form === "single") return [expectedAnswer[0]];
  if (form === "multiple") {
    // 刻意反转勾选顺序，验证多选题顺序无关
    return expectedAnswer.slice().reverse();
  }
  if (form === "sequence") {
    // 混合空格与中文/英文逗号分隔，验证拆分纯函数
    return expectedAnswer
      .map((item, i) => (i === 0 ? item : i % 2 === 1 ? `，${item}` : `, ${item}`))
      .join(" ");
  }
  // integer / text：保留字符串原貌（含 postfix 内部空格），前后加空白检验 trim
  return `  ${expectedAnswer[0]}  `;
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
  const { normalizeQuizAnswerForGrade, buildGradeSubmission } = await loadTsModule("panels/quiz.ts");

  const runner = createWasmRunner();
  const compiler = new CompilerService(runner);

  // ---------- 1. 校验 cfg.ts 与 docs/report/figures/fact_cfg.dot 完全一致 ----------
  const factPath = path.join(ROOT_DIR, "examples", "fact.pl0");
  if (!fs.existsSync(factPath)) throw new Error("缺失贯穿例文件：" + factPath);
  const factSrc = fs.readFileSync(factPath, "utf8").replace(/\r\n/g, "\n");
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
  const rawCfgs = buildModuleCfg(factCompiled.dump.quad, factCompiled.dump.symtab);
  const cfgActual = rawCfgs.map((fn) => ({
    proc: fn.proc,
    name: fn.name,
    blocks: fn.blocks.map((b) => ({ id: b.id, start: b.start, end: b.end })),
    edges: fn.edges.map((e) => ({ from: e.from, to: e.to, label: e.label })),
  }));
  assertEqual(cfgActual, dotExpected, "examples/fact.pl0 CFG 基本块与边 vs fact_cfg.dot");

  // 确认跨层跳转边（如 demo 与 fact 中的 B2 -> B4）被准确识别为 isCrossLayer，触发侧面绕行
  for (const fn of rawCfgs) {
    const b2ToB4 = fn.edges.find((e) => e.from === 2 && e.to === 4);
    if (!b2ToB4 || !b2ToB4.isCrossLayer) {
      throw new Error(`CFG 过程 ${fn.name} 的跨层边 B2 -> B4 未标记 isCrossLayer`);
    }
  }
  console.log("[通过] cfg.ts 对 examples/fact.pl0 的基本块、边及跨层绕行标记与 fact_cfg.dot 完全一致");

  // ---------- 2. 遍历 tests/cases 下全部可编译 PL/0 程序，校验规则栈平衡且以空栈结束 ----------
  const casesDir = path.join(ROOT_DIR, "tests", "cases");
  const metas = walkMetaFiles(casesDir);
  if (metas.length === 0) throw new Error("tests/cases 下未扫描到任何 meta.json");

  const pl0Programs = [{ label: "examples/fact.pl0", sourcePath: factPath }];
  for (const metaPath of metas) {
    const meta = JSON.parse(fs.readFileSync(metaPath, "utf8"));
    const lang = meta.lang || "pl0";
    if (lang !== "pl0") continue;
    const srcName = meta.source || "prog.pl0";
    const srcPath = path.join(path.dirname(metaPath), srcName);
    if (!fs.existsSync(srcPath)) {
      throw new Error(`用例配置指向的源码文件不存在（严禁静默跳过）：${srcPath}`);
    }
    const label = path.relative(casesDir, path.dirname(metaPath)).split(path.sep).join("/");
    pl0Programs.push({ label, sourcePath: srcPath });
  }

  let compiledValidCount = 0;
  for (const prog of pl0Programs) {
    const src = fs.readFileSync(prog.sourcePath, "utf8").replace(/\r\n/g, "\n");
    const res = await compiler.compile({
      source: src,
      lang: "pl0",
      level: 0,
      profile: "basic",
      viewsOverride: "tokens,events",
    });
    if (!res.ok) continue; // 编译错误用例不要求生成合法完整事件树
    if (!res.dump?.events || !res.dump?.tokens || res.dump.events.length === 0) {
      throw new Error(`可编译 PL/0 程序未导出 events/tokens：${prog.label}`);
    }
    const trace = buildRuleStackTrace(res.dump.events, res.dump.tokens);
    if (!trace.balanced || trace.finalStack.length !== 0) {
      throw new Error(
        `规则栈播放结束不为空或不平衡（${prog.label}）：balanced=${trace.balanced}, finalLen=${trace.finalStack.length}`
      );
    }
    if (trace.steps.length !== res.dump.events.length) {
      throw new Error(`规则栈步数与事件数不匹配：${prog.label}`);
    }
    compiledValidCount++;
  }
  if (compiledValidCount === 0) {
    throw new Error("未找到任何可编译通过的 PL/0 程序进行规则栈校验");
  }
  console.log(
    `[通过] 规则栈全量校验通过：共验证 ${compiledValidCount} 个可编译 PL/0 程序（无静默跳过），全部平衡且播放结束为空栈`
  );

  // ---------- 3. 答辩自测 9 种题型（覆盖 11 种 kind 与 5 种 form）纯函数 + --grade 100% 判对回归 ----------
  const quizTopics = [
    "frame",
    "backpatch",
    "postfix",
    "triples",
    "indirect_order",
    "semantic_rule",
    "attribute_value",
    "attribute_dependency",
    "explain_chain",
  ];
  const seenKinds = new Set();
  const seenForms = new Set();
  let totalQuizChecked = 0;

  for (const topic of quizTopics) {
    const genRaw = await runner.exec(
      [
        "quiz",
        "prog.pl0",
        "--profile=advanced",
        `--topic=${topic}`,
        "--seed=1",
        "--count=20",
        "--answers",
        "--json",
      ],
      { "prog.pl0": factSrc },
      ""
    );
    if (genRaw.code !== 0 || !genRaw.stdout.trim().startsWith("{")) {
      throw new Error(`quiz 出题失败（topic=${topic}）：${genRaw.stderr || genRaw.stdout}`);
    }
    const genPayload = JSON.parse(genRaw.stdout);
    const questions = genPayload.quiz?.questions || [];
    const keys = genPayload.quiz?.keys || [];
    if (questions.length === 0) {
      throw new Error(`examples/fact.pl0 在 topic=${topic} 下未生成任何题目`);
    }

    const uiAnswersMap = new Map();
    for (const q of questions) {
      seenKinds.add(q.kind);
      seenForms.add(q.form);
      const key = keys.find((k) => k.question === q.id);
      if (!key) throw new Error(`题目缺少标准答案 key：${q.id}`);
      const simulatedInput = simulateUiInput(q.form, key.answer);
      const normalized = normalizeQuizAnswerForGrade(q.form, simulatedInput);
      uiAnswersMap.set(q.id, normalized);
    }

    const submission = buildGradeSubmission(questions, uiAnswersMap);
    const graded = await compiler.gradeQuiz({
      source: factSrc,
      profile: "advanced",
      seed: 1,
      count: 20,
      topic,
      answers: submission,
    });
    if (!graded.ok || !graded.payload) {
      throw new Error(`quiz 判题失败（topic=${topic}）：${graded.error}`);
    }
    const verdicts = graded.payload.grade || [];
    if (verdicts.length !== questions.length) {
      throw new Error(`判题返回数量不匹配（topic=${topic}）：${verdicts.length} != ${questions.length}`);
    }
    for (const v of verdicts) {
      totalQuizChecked++;
      if (!v.correct) {
        throw new Error(
          `答辩自测判题未通过（topic=${topic}, id=${v.question}）：given=${JSON.stringify(v.given)} expected=${JSON.stringify(v.expected)}`
        );
      }
    }
  }

  for (const requiredForm of ["single", "multiple", "integer", "sequence", "text"]) {
    if (!seenForms.has(requiredForm)) {
      throw new Error(`答辩自测回归未覆盖作答形态：${requiredForm}`);
    }
  }
  console.log(
    `[通过] 答辩自测 9 种题型分组（${seenKinds.size} 种具体题型、5 种作答形态、共 ${totalQuizChecked} 题）经纯函数与 --grade 100% 判对`
  );

  // ---------- 4. 校验 compiler.ts 与 server.py /api/compile 结果一致 ----------
  const port = 18000 + Math.floor(Math.random() * 10000);
  const { child, baseUrl } = await startServerPy(pythonExe, pl0Path, port);
  try {
    const gcdPath = path.join(ROOT_DIR, "tests", "cases", "cminus", "gcd", "prog.cm");
    if (!fs.existsSync(gcdPath)) throw new Error("缺失 C- gcd 用例文件：" + gcdPath);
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
      {
        name: "cminus gcd -O2",
        source: fs.readFileSync(gcdPath, "utf8").replace(/\r\n/g, "\n"),
        lang: "cminus",
        level: 2,
        views: "quad,opt_quad,pcode,symtab",
      },
    ];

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
