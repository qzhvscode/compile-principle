/*
 * 程序名：check_vm.js
 * 所属模块：在线工作台（C 负责）
 * 功能：核对工作台里的 JS 解释器（web/js/vm.js）和 D 的虚拟机是否一致。
 *       对 tests/cases 里每个 active 的运行用例、每个优化级别、每组输入：
 *       1. pl0 dump --what=pcode --json 取 P-code，交给 vm.js 运行；
 *       2. pl0 trace --max-steps=N 取 D 的虚拟机前 N 步的 PC、B、T；
 *       3. pl0 run --json 取 D 的最终输出、总步数和出错信息；
 *       逐步比较 PC、B、T，再比较输出、出错信息和总步数。
 * 对应课件：无（验证工具）
 * 用法：node web/tests/check_vm.js <pl0 可执行文件> [--levels=0,1,2] [--limit=20000]
 * 输出：每个不一致的用例一行，最后一行汇总；有不一致时退出码为 1
 * 作者：刘通良（C）    日期：2026-12-15
 */

var fs = require("fs");
var path = require("path");
var childProcess = require("child_process");
var vm = require("../js/vm.js");

var ROOT = path.resolve(__dirname, "..", "..");
var CASES = path.join(ROOT, "tests", "cases");

var CHILD_ENV = null; // 试出来能让 pl0 正常启动的环境变量

// 一般直接用当前环境变量；用 msys64 编出来的 pl0.exe 在 PATH 里先找到 Git 自带的旧版 DLL 时
// 会启动失败，这时把 msys64 的 ucrt64 放到 PATH 最前面再试一次（和 server.py 一样）
function childEnv(pl0) {
  if (CHILD_ENV) return CHILD_ENV;
  var env = Object.assign({}, process.env);
  var ok = childProcess.spawnSync(pl0, ["version"], { env: env, timeout: 20000 }).status === 0;
  if (!ok && process.platform === "win32" && fs.existsSync("C:/msys64/ucrt64/bin")) {
    var fixed = Object.assign({}, env);
    var key = fixed.Path !== undefined ? "Path" : "PATH"; // Windows 上环境变量名可能是 Path
    fixed[key] = "C:\\msys64\\ucrt64\\bin;" + (fixed[key] || "");
    if (childProcess.spawnSync(pl0, ["version"], { env: fixed, timeout: 20000 }).status === 0) env = fixed;
  }
  CHILD_ENV = env;
  return env;
}

function runPl0(pl0, args) {
  var done = childProcess.spawnSync(pl0, args, {
    encoding: "utf8", env: childEnv(pl0), maxBuffer: 256 * 1024 * 1024, timeout: 120000
  });
  return { code: done.status, out: done.stdout || "", err: done.stderr || "" };
}

// 从一段文字里找出 JSON 行
function jsonLines(text) {
  var found = [];
  var lines = text.split(/\r?\n/);
  for (var k = 0; k < lines.length; k++) {
    var line = lines[k].trim();
    if (line.charAt(0) !== "{") continue;
    try {
      found.push(JSON.parse(line));
    } catch (e) {
      // 不是 JSON，跳过
    }
  }
  return found;
}

// 递归找出 dir 下所有 meta.json（有的用例放在 runtime/backend/ 这样更深一层的目录里）
function findMeta(dir, found) {
  var names = fs.readdirSync(dir).sort();
  for (var k = 0; k < names.length; k++) {
    var full = path.join(dir, names[k]);
    if (fs.statSync(full).isDirectory()) findMeta(full, found);
    else if (names[k] === "meta.json") found.push(full);
  }
  return found;
}

// 读出所有 active、期望正常运行或运行出错的用例
function loadCases() {
  var cases = [];
  var metas = findMeta(CASES, []);
  for (var n = 0; n < metas.length; n++) {
    var caseDir = path.dirname(metas[n]);
    var meta = JSON.parse(fs.readFileSync(metas[n], "utf8"));
    var expect = meta.expect || "run";
    if (meta.status !== "active" || (expect !== "run" && expect !== "runtime-error")) continue;
    var source = path.join(caseDir, meta.source || "prog.pl0");
    if (!fs.existsSync(source)) continue;
    var langArgs = [];
    if (meta.lang === "cminus" && path.extname(source) !== ".cm") langArgs = ["--lang=cminus"];
    var inputs = [];
    var runs = meta.runs || [];
    for (var r = 0; r < runs.length; r++) inputs.push(runs[r].input || "");
    if (inputs.length === 0) inputs.push("");
    var name = path.relative(CASES, caseDir).split(path.sep).join("/");
    cases.push({ name: name, source: source, langArgs: langArgs, inputs: inputs });
  }
  return cases;
}

function checkOne(pl0, item, level, inputText, limit) {
  var opt = "-O" + level;
  var tokens = vm.splitInput(inputText).join(",");
  var dumped = runPl0(pl0, ["dump", item.source, opt, "--what=pcode", "--json"].concat(item.langArgs));
  if (dumped.code !== 0) return "pl0 dump 失败：" + dumped.err.trim().slice(0, 200);
  var code = JSON.parse(dumped.out).pcode;
  var mine = vm.runProgram(code, inputText, limit, false);

  var traced = runPl0(pl0, ["trace", item.source, opt, "--input=" + tokens, "--max-steps=" + limit].concat(item.langArgs));
  var records = [];
  var lines = traced.err.split(/\r?\n/);
  for (var k = 0; k < lines.length; k++) {
    var match = /^step=(\d+) PC=(-?\d+) B=(-?\d+) T=(-?\d+) /.exec(lines[k]);
    if (match) records.push([Number(match[2]), Number(match[3]), Number(match[4])]);
  }
  var ran = runPl0(pl0, ["run", item.source, opt, "--input=" + tokens, "--json"].concat(item.langArgs));
  // 有警告时还会多出一行诊断 JSON，只认带 output 或 error 的那一行
  var finals = jsonLines(ran.out + "\n" + ran.err);
  var final = { error: ran.err.trim() };
  for (var f = 0; f < finals.length; f++) {
    if (finals[f].output !== undefined || finals[f].error !== undefined) final = finals[f];
  }
  var check = vm.compareWithTrace(mine, { records: records, final: final });
  if (records.length === 0) return "pl0 trace 没有输出";
  return check.ok ? "" : check.message;
}

function main() {
  var args = process.argv.slice(2);
  var pl0 = "";
  var levels = [0, 1, 2];
  var limit = 20000;
  for (var k = 0; k < args.length; k++) {
    if (args[k].indexOf("--levels=") === 0) levels = args[k].substring(9).split(",").map(Number);
    else if (args[k].indexOf("--limit=") === 0) limit = Number(args[k].substring(8));
    else pl0 = path.resolve(args[k]);
  }
  if (!pl0) {
    console.log("用法：node web/tests/check_vm.js <pl0 可执行文件> [--levels=0,1,2] [--limit=20000]");
    return 2;
  }
  var cases = loadCases();
  var total = 0;
  var bad = 0;
  for (var c = 0; c < cases.length; c++) {
    for (var l = 0; l < levels.length; l++) {
      for (var i = 0; i < cases[c].inputs.length; i++) {
        total++;
        var problem = checkOne(pl0, cases[c], levels[l], cases[c].inputs[i], limit);
        if (problem) {
          bad++;
          console.log("[不一致] " + cases[c].name + " -O" + levels[l] + " 第 " + (i + 1) + " 组输入：" + problem);
        }
      }
    }
  }
  console.log("核对 " + cases.length + " 个用例、" + total + " 组（用例×级别×输入）：一致 " + (total - bad) + "，不一致 " + bad);
  return bad ? 1 : 0;
}

process.exitCode = main();
