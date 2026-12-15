/*
 * 程序名：check_vm.js
 * 所属模块：在线工作台（C 负责）
 * 功能：核对工作台里的 JS 解释器（web/js/vm.js）和 D 的虚拟机是否一致。
 *       对 tests/cases 里每个 active 的运行用例、每个优化级别、每组输入：
 *       1. pl0 dump --what=pcode --json 取 P-code，交给 vm.js 运行；
 *       2. pl0 trace --max-steps=N 取 D 的虚拟机前 N 步的 PC、B、T；
 *       3. pl0 run --json 取 D 的最终输出、总步数和出错信息；
 *       逐步比较 PC、B、T，再比较输出、出错信息和总步数。
 *       另外检查两处单独的问题：死递归时快照总量有上限、不会把内存吃光；
 *       text.js 把 pl0 给的 UTF-8 字节位置换算成 JS 下标（源程序里有中文时）。
 * 对应课件：无（验证工具）
 * 用法：node web/tests/check_vm.js <pl0 可执行文件> [--levels=0,1,2] [--limit=20000]
 * 输出：每个不一致的用例一行，最后一行汇总；有不一致时退出码为 1
 * 作者：刘通良（C）    日期：2026-12-15
 */

var fs = require("fs");
var os = require("os");
var path = require("path");
var childProcess = require("child_process");
var vm = require("../js/vm.js");
var text = require("../js/text.js");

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

// 只有 call f 的死递归：一直到栈溢出才停，栈越来越深，每步都复制整个栈的话内存会暴涨
var DEAD_SOURCE = "program dead;\nprocedure f();\nbegin\n  call f\nend\nbegin\n  call f\nend\n";

function checkDeadRecursion(pl0, limit) {
  var file = path.join(os.tmpdir(), "pl0_dead_" + process.pid + ".pl0");
  fs.writeFileSync(file, DEAD_SOURCE);
  var problems = [];
  var dumped = runPl0(pl0, ["dump", file, "--what=pcode", "--json"]);
  if (dumped.code !== 0) {
    fs.unlinkSync(file);
    return ["pl0 dump 失败：" + dumped.err.trim().slice(0, 200)];
  }
  var result = vm.runProgram(JSON.parse(dumped.out).pcode, "", limit, true); // 和页面一样带整个栈
  var cells = 0;
  for (var k = 0; k < result.snapshots.length; k++) cells += vm.snapshotSize(result.snapshots[k]);
  if (cells > vm.MAX_RECORD_CELLS) problems.push("快照存了 " + cells + " 个单元，超过上限 " + vm.MAX_RECORD_CELLS);
  if (!result.truncated) problems.push("没有标记 truncated");
  if (result.error.indexOf("栈溢出") < 0) problems.push("应该报栈溢出，实际是“" + result.error + "”");
  // 记下来的那几步也要和 D 的虚拟机一致
  var traced = runPl0(pl0, ["trace", file, "--max-steps=" + limit]);
  var records = [];
  var lines = traced.err.split(/\r?\n/);
  for (var j = 0; j < lines.length; j++) {
    var match = /^step=(\d+) PC=(-?\d+) B=(-?\d+) T=(-?\d+) /.exec(lines[j]);
    if (match) records.push([Number(match[2]), Number(match[3]), Number(match[4])]);
  }
  var ran = runPl0(pl0, ["run", file, "--json"]);
  var finals = jsonLines(ran.out + "\n" + ran.err);
  var final = finals.length ? finals[finals.length - 1] : {};
  var check = vm.compareWithTrace(result, { records: records, final: final });
  if (!check.ok) problems.push(check.message);
  fs.unlinkSync(file);
  return problems;
}

// pl0 报的位置按 UTF-8 字节算，text.js 换算成 JS 下标和列号
function checkText() {
  var problems = [];
  var s = "/* 中文注释 */ void main(void){ x = 1; }";
  var index = text.byteOffsetToIndex(s, 36); // pl0 对 x 报的 offset 是 36
  if (index !== 28) problems.push("“中文注释”那行的 x 应该是下标 28，算出来 " + index);
  if (text.columnOf(s, 28) !== 29) problems.push("x 应该在第 29 列，算出来 " + text.columnOf(s, 28));
  var t = "a\n😀b"; // 表情符号 UTF-8 4 个字节，JS 里占两个下标
  if (text.byteOffsetToIndex(t, 6) !== 4) problems.push("表情符号后面的 b 应该是下标 4，算出来 " + text.byteOffsetToIndex(t, 6));
  if (text.byteOffsetToIndex("abc", 99) !== 3) problems.push("超出末尾时应该返回字符串长度");
  return problems;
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
  var bad = 0;
  var special = checkText().concat(checkDeadRecursion(pl0, limit));
  for (var s = 0; s < special.length; s++) console.log("[不一致] " + special[s]);
  if (special.length) bad++;
  console.log("死递归快照上限、UTF-8 位置换算：" + (special.length ? "有问题" : "通过"));

  var cases = loadCases();
  var total = 0;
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
  var caseBad = bad - (special.length ? 1 : 0);
  console.log("核对 " + cases.length + " 个用例、" + total + " 组（用例×级别×输入）：一致 " + (total - caseBad) + "，不一致 " + caseBad);
  return bad ? 1 : 0;
}

process.exitCode = main();
