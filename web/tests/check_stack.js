/*
 * 程序名：check_stack.js
 * 所属模块：编译工作台（C 负责）
 * 功能：回归测试 web/js/stack.js 的深栈/浅栈行选择逻辑 selectStackRows：
 *       1. 200 层深递归程序在返回途中还剩 100、50、10 个活动记录时，
 *          B 行、T 行、主程序各行均可见，总行数不超过 400 + 50 + 主程序单元数，
 *          且省略区间与已画地址不重叠、不遗漏；
 *       2. 浅栈用例（examples/fact.pl0 输入 5）全过程无任何省略。
 * 用法：node web/tests/check_stack.js <pl0 可执行文件>
 * 输出：每项检查结果；全部通过退出码为 0，否则为 1
 */

var fs = require("fs");
var os = require("os");
var path = require("path");
var childProcess = require("child_process");
var vm = require("../js/vm.js");
var stack = require("../js/stack.js");

var ROOT = path.resolve(__dirname, "..", "..");

var CHILD_ENV = null;

function childEnv(pl0) {
  if (CHILD_ENV) return CHILD_ENV;
  var env = Object.assign({}, process.env);
  var ok = childProcess.spawnSync(pl0, ["version"], { env: env, timeout: 20000 }).status === 0;
  if (!ok && process.platform === "win32") {
    var candidates = [];
    if (process.env.PL0_MINGW_BIN) candidates.push(process.env.PL0_MINGW_BIN);
    candidates.push("C:\\msys64\\ucrt64\\bin", "D:\\ProgrammingEnv\\msys64\\ucrt64\\bin");
    for (var i = 0; i < candidates.length; i++) {
      if (!fs.existsSync(candidates[i])) continue;
      var fixed = Object.assign({}, env);
      var key = fixed.Path !== undefined ? "Path" : "PATH";
      fixed[key] = candidates[i] + ";" + (fixed[key] || "");
      if (childProcess.spawnSync(pl0, ["version"], { env: fixed, timeout: 20000 }).status === 0) {
        env = fixed;
        break;
      }
    }
  }
  CHILD_ENV = env;
  return env;
}

function dumpPcode(pl0, sourceFile) {
  var done = childProcess.spawnSync(pl0, ["dump", sourceFile, "--what=pcode", "--json"], {
    encoding: "utf8",
    env: childEnv(pl0),
    maxBuffer: 64 * 1024 * 1024,
    timeout: 60000
  });
  if (done.status !== 0) {
    throw new Error("pl0 dump 失败：" + (done.stderr || done.stdout || "").trim());
  }
  return JSON.parse(done.stdout).pcode;
}

// 校验已画地址与省略区间完整覆盖 [0..top]，不重叠、不遗漏
function checkPartition(sel, top, label) {
  var problems = [];
  var counts = new Uint8Array(top + 1);
  for (var i = 0; i < sel.addrs.length; i++) {
    var a = sel.addrs[i];
    if (a < 0 || a > top) {
      problems.push(label + "：地址越界 " + a + "（范围 0.." + top + "）");
      continue;
    }
    counts[a]++;
    if (i > 0 && sel.addrs[i - 1] <= a) {
      problems.push(label + "：地址未严格递减（" + sel.addrs[i - 1] + " -> " + a + "）");
    }
  }
  for (var g = 0; g < sel.gaps.length; g++) {
    var gap = sel.gaps[g];
    if (gap.from > gap.to || gap.from < 0 || gap.to > top) {
      problems.push(label + "：非法省略区间 " + gap.from + "–" + gap.to);
      continue;
    }
    for (var addr = gap.from; addr <= gap.to; addr++) {
      counts[addr]++;
    }
  }
  var missing = [];
  var dup = [];
  for (var k = 0; k <= top; k++) {
    if (counts[k] === 0) missing.push(k);
    else if (counts[k] > 1) dup.push(k);
  }
  if (missing.length) {
    problems.push(label + "：遗漏地址共 " + missing.length + " 个（首=" + missing[0] + "，末=" + missing[missing.length - 1] + "）");
  }
  if (dup.length) {
    problems.push(label + "：重复地址共 " + dup.length + " 个（首=" + dup[0] + "，末=" + dup[dup.length - 1] + "）");
  }
  return problems;
}

var DEEP_SOURCE = [
  "program p; var r",
  "procedure f(k);",
  "begin if k > 0 then call f(k-1); r := r+1 end",
  "begin call f(200); write(r) end"
].join("\n") + "\n";

function checkDeepRecursion(pl0) {
  var problems = [];
  var file = path.join(os.tmpdir(), "pl0_deep_stack_" + process.pid + ".pl0");
  fs.writeFileSync(file, DEEP_SOURCE, "utf8");
  var code;
  try {
    code = dumpPcode(pl0, file);
  } finally {
    if (fs.existsSync(file)) fs.unlinkSync(file);
  }
  var run = vm.runProgram(code, "", 20000, true);
  if (run.error) return ["200 层递归运行失败：" + run.error];
  if (run.output.join(",") !== "201") return ["200 层递归期望输出 201，实际：" + run.output.join(",")];

  var peakFrames = 0;
  var peakIdx = -1;
  for (var i = 0; i < run.snapshots.length; i++) {
    if (run.snapshots[i].frames.length > peakFrames) {
      peakFrames = run.snapshots[i].frames.length;
      peakIdx = i;
    }
  }
  if (peakFrames < 201) {
    return ["200 层递归峰值活动记录数不足：" + peakFrames + "（truncated=" + run.truncated + "）"];
  }

  var targets = [100, 50, 10];
  for (var t = 0; t < targets.length; t++) {
    var want = targets[t];
    var snap = null;
    for (var s = peakIdx + 1; s < run.snapshots.length; s++) {
      if (run.snapshots[s].frames.length === want) {
        snap = run.snapshots[s];
        break;
      }
    }
    if (!snap) {
      problems.push("返回途中未找到剩 " + want + " 个活动记录的快照（truncated=" + run.truncated + "）");
      continue;
    }
    var live = stack.liveTop(snap.frames, snap);
    var mainTop = stack.mainFrameTop(snap.frames, snap);
    var top = Math.max(snap.stack.length - 1, snap.t, live);
    var mainCells = mainTop + 1;
    var sel = stack.selectStackRows(snap, live, mainTop);
    var label = "深递归返回剩 " + want + " 帧（step=" + snap.step + " B=" + snap.b + " T=" + snap.t + " top=" + top + "）";

    var addrSet = {};
    for (var k = 0; k < sel.addrs.length; k++) addrSet[sel.addrs[k]] = true;

    if (!addrSet[snap.b]) problems.push(label + "：缺少 B 行（addr=" + snap.b + "）");
    if (!addrSet[snap.t]) problems.push(label + "：缺少 T 行（addr=" + snap.t + "）");
    for (var m = 0; m <= mainTop; m++) {
      if (!addrSet[m]) {
        problems.push(label + "：缺少主程序单元 addr=" + m);
        break;
      }
    }
    var limit = 400 + 50 + mainCells;
    if (sel.addrs.length > limit) {
      problems.push(label + "：画出单元数 " + sel.addrs.length + " 超过上限 " + limit);
    }
    problems = problems.concat(checkPartition(sel, top, label));
  }
  return problems;
}

function checkShallowFact(pl0) {
  var problems = [];
  var factPath = path.join(ROOT, "examples", "fact.pl0");
  var code = dumpPcode(pl0, factPath);
  var run = vm.runProgram(code, "5", 20000, true);
  if (run.error) return ["阶乘用例运行失败：" + run.error];
  if (run.output.join(",") !== "120") return ["阶乘输入 5 期望 120，实际：" + run.output.join(",")];

  for (var i = 0; i < run.snapshots.length; i++) {
    var snap = run.snapshots[i];
    var live = stack.liveTop(snap.frames, snap);
    var mainTop = stack.mainFrameTop(snap.frames, snap);
    var top = Math.max(snap.stack.length - 1, snap.t, live);
    var sel = stack.selectStackRows(snap, live, mainTop);
    if (sel.gaps.length !== 0) {
      problems.push("浅栈阶乘第 " + i + " 步出现不应有的省略区间：" + JSON.stringify(sel.gaps));
      break;
    }
    if (sel.addrs.length !== top + 1) {
      problems.push("浅栈阶乘第 " + i + " 步画出单元数 " + sel.addrs.length + " != " + (top + 1));
      break;
    }
    var part = checkPartition(sel, top, "浅栈阶乘第 " + i + " 步");
    if (part.length) {
      problems = problems.concat(part);
      break;
    }
  }
  return problems;
}

function main() {
  var args = process.argv.slice(2);
  if (!args.length) {
    console.log("用法：node web/tests/check_stack.js <pl0 可执行文件>");
    return 2;
  }
  var pl0 = path.resolve(args[0]);
  var deepProblems = checkDeepRecursion(pl0);
  var shallowProblems = checkShallowFact(pl0);
  var all = deepProblems.concat(shallowProblems);
  for (var i = 0; i < all.length; i++) {
    console.log("[失败] " + all[i]);
  }
  if (all.length) {
    console.log("运行栈截断回归测试失败，共 " + all.length + " 处问题");
    return 1;
  }
  console.log("运行栈截断回归测试通过（200 层深递归返回 100/50/10 帧 + 浅栈阶乘无省略）");
  return 0;
}

process.exitCode = main();
