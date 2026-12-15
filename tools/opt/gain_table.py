#!/usr/bin/env python3
"""生成 -O0 / -O1 / -O2 优化收益表（合规 C20；实现方案 §8 末段：只写实测结果，没有收益的如实写“无收益”）。

  python tools/opt/gain_table.py --pl0 build/mingw/bin/pl0.exe
      写 docs/report/C/evidence/opt-gain.md（报告用）和 opt-gain.csv（每组输入一行，供画图）
  python tools/opt/gain_table.py --pl0 ... -k opt/ --out-dir build/opt-gain
      只跑路径含 opt/ 的用例，写到别处（ctest 用这种方式检查脚本本身）

对 tests/cases 中 status 为 active、期望正常运行的每个用例的每组输入，在三个优化级别下分别取：
  四元式条数  pl0 dump --what=opt_quad --json 中各过程四元式条数之和（-O0 就是没优化的四元式）
  P-code 条数 pl0 build 输出的指令行数（不含 .proc / .slot 说明行）
  执行步数    pl0 run --json 的 steps，即 VM 实际执行的指令条数，与机器快慢无关
  乘除次数    pl0 trace 中实际执行的 OPR 0,4（乘）、OPR 0,5（除）、OPR 0,7（取模）条数
  峰值栈深    pl0 run --json 的 peakStack
  生效的 pass pl0 run --remarks --json 写到标准错误的备注，按 pass 统计“已优化”的条数
同时核对两件事，不一致时照样写表，但退出码为 1：三个级别的输出都等于用例期望；trace 的步数等于 run 报告的 steps。
"""
from __future__ import annotations

import argparse
import csv
import io
import json
import os
import math
import re
import statistics
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CASES = ROOT / "tests" / "cases"
LEVELS = ("-O0", "-O1", "-O2")
MULDIV = {"OPR 0,4": "乘", "OPR 0,5": "除", "OPR 0,7": "取模"}
TRACE_OP = re.compile(r"^step=\d+ PC=\d+ B=-?\d+ T=-?\d+ (\w+ -?\d+,-?\d+)")


@dataclass
class Program:
    rel: str            # tests/cases 下的相对路径
    title: str
    source: Path
    args: list[str]
    runs: list[dict]
    quads: dict[str, int] = field(default_factory=dict)
    pcode: dict[str, int] = field(default_factory=dict)
    applied: dict[str, dict[str, int]] = field(default_factory=dict)   # 级别 → pass → 已优化条数
    missed: dict[str, dict[str, int]] = field(default_factory=dict)


@dataclass
class Run:
    program: Program
    index: int
    input: str
    expected: list[str]
    output: dict[str, list[str]] = field(default_factory=dict)
    steps: dict[str, int] = field(default_factory=dict)
    muldiv: dict[str, int] = field(default_factory=dict)
    peak: dict[str, int] = field(default_factory=dict)
    problems: list[str] = field(default_factory=list)


def normalize(text: str) -> list[str]:
    return [line.rstrip() for line in text.replace("\r\n", "\n").strip("\n").split("\n")] if text.strip() else []


def load_programs(keyword: str | None) -> list[Program]:
    programs = []
    for meta_path in sorted(CASES.rglob("meta.json")):
        rel = meta_path.parent.relative_to(CASES).as_posix()
        if keyword and keyword not in rel:
            continue
        meta = json.loads(meta_path.read_text(encoding="utf-8"))
        source_name = meta.get("source", "prog.pl0")
        if meta.get("lang") == "cminus" or source_name.endswith(".cm"):
            continue
        if meta.get("status") != "active" or meta.get("expect", "run") != "run":
            continue
        args = [a for a in meta.get("args", []) if not re.fullmatch(r"-O\d", a)]
        programs.append(Program(rel, meta.get("title", ""), meta_path.parent / source_name, args,
                                meta.get("runs") or [{"input": "", "output": ""}]))
    return programs


class Pl0:
    def __init__(self, exe: str, timeout: float):
        self.exe, self.timeout = exe, timeout

    def __call__(self, *args: str, stdin: str = "") -> subprocess.CompletedProcess:
        return subprocess.run([self.exe, *args], input=stdin, capture_output=True, text=True,
                              encoding="utf-8", errors="replace", timeout=self.timeout)


def measure_program(pl0: Pl0, prog: Program) -> None:
    for level in LEVELS:
        dump = pl0("dump", str(prog.source), *prog.args, level, "--what=opt_quad", "--json")
        prog.quads[level] = sum(len(p["code"]) for p in json.loads(dump.stdout)["opt_quad"])
        build = pl0("build", str(prog.source), *prog.args, level)
        prog.pcode[level] = sum(1 for line in build.stdout.splitlines() if line.strip() and not line.startswith("."))


def measure_run(pl0: Pl0, run: Run) -> None:
    try:
        measure_run_levels(pl0, run)
    except subprocess.TimeoutExpired as e:
        run.problems.append(f"超时（{e.timeout:.0f} 秒）：{' '.join(map(str, e.cmd[1:2]))}")
        for d in (run.steps, run.muldiv, run.peak):
            for level in LEVELS:
                d.setdefault(level, 0)
        for d in (run.program.applied, run.program.missed):
            for level in LEVELS:
                d.setdefault(level, {})


def measure_run_levels(pl0: Pl0, run: Run) -> None:
    prog = run.program
    for level in LEVELS:
        p = pl0("run", str(prog.source), *prog.args, level, "--json", "--remarks", stdin=run.input)
        report = json.loads(p.stdout.strip().splitlines()[-1])
        run.output[level] = [str(v) for v in report["output"]]
        run.steps[level], run.peak[level] = report["steps"], report["peakStack"]
        if run.index == 0:
            remarks = json.loads(p.stderr.strip().splitlines()[0])["remarks"]
            prog.applied[level], prog.missed[level] = {}, {}
            for r in remarks:
                bucket = prog.applied[level] if r["kind"] == "applied" else prog.missed[level]
                bucket[r["pass"]] = bucket.get(r["pass"], 0) + 1
        if p.returncode != 0 or run.output[level] != run.expected:
            run.problems.append(f"{level} 退出码 {p.returncode}、输出 {run.output[level]}，期望 {run.expected}")
        t = pl0("trace", str(prog.source), *prog.args, level, stdin=run.input)   # 轨迹写标准错误
        steps = muldiv = 0
        for line in t.stderr.splitlines():
            m = TRACE_OP.match(line)
            if m:
                steps += 1
                muldiv += m.group(1) in MULDIV
        run.muldiv[level] = muldiv
        if steps != run.steps[level]:
            run.problems.append(f"{level} trace 数出 {steps} 步，run 报告 {run.steps[level]} 步")


# ---------- 生成表格 ----------

def pass_titles() -> list[tuple[str, str, int]]:
    """从 pass_manager.cpp 的 kPasses 读 pass 名、中文说明和最低级别，避免两边写法不一致。"""
    text = (ROOT / "src" / "opt" / "pass_manager.cpp").read_text(encoding="utf-8")
    return [(m[0], m[1], int(m[2])) for m in re.findall(r'Pass\{"(\w+)", "([^"]+)", (\d)', text)]


def pct(before: int, after: int) -> str:
    if before == after:
        return "0"
    if before == 0:
        return "—"
    return f"{(after - before) * 100 / before:+.1f}%"


def table(header: list[str], rows: list[list[object]], align: str = "") -> str:
    align = align or "l" + "r" * (len(header) - 1)
    marks = ["---:" if a == "r" else "---" for a in align]
    lines = ["| " + " | ".join(header) + " |", "|" + "|".join(marks) + "|"]
    lines += ["| " + " | ".join(str(c) for c in row) + " |" for row in rows]
    return "\n".join(lines)


def show_input(text: str) -> str:
    text = " ".join(text.split())
    return "（无）" if not text else (text if len(text) <= 24 else text[:22] + "…")


def applied_text(prog: Program, level: str = "-O2") -> str:
    got = prog.applied.get(level, {})
    return "、".join(f"{name} {got[name]}" for name, _, _ in pass_titles() if name in got) or "—"


def three(d: dict[str, int]) -> str:
    return " / ".join(str(d[level]) for level in LEVELS)


def render_markdown(programs: list[Program], runs: list[Run], argv: str) -> str:
    out = io.StringIO()
    w = lambda s="": out.write(s + "\n")  # noqa: E731
    n_inputs = len(runs)
    w("# 优化收益表（-O0 / -O1 / -O2）")
    w()
    w(f"> 由 `{argv}` 生成，不要手改。改了优化器或用例后重新运行即可。")
    w()
    w(f"数据来自 `tests/cases` 中 status 为 active、期望正常运行的 {len(programs)} 个程序，共 {n_inputs} 组输入，"
      "全部是实测值（实现方案 §8 末段、合规 C20）。")
    bad = [r for r in runs if r.problems]
    if bad:
        w(f"**有 {len(bad)} 组输入核对不通过，见文末“核对问题”，下面的数字不能用。**")
    else:
        w("三个级别的输出都与用例期望一致；trace 逐条数出的步数与 `run --json` 报告的 steps 一致。")
    w()
    w("- **四元式条数**：`pl0 dump --what=opt_quad`，各过程之和。**P-code 条数**：`pl0 build` 生成的指令条数。")
    w("- **执行步数**：VM 实际执行的指令条数，与机器快慢无关，所以不用秒表计时。")
    w("- **乘除次数**：trace 中实际执行的乘、除、取模指令条数。VM 里乘法和加法各算一步，"
      "而且后端把只用一次的临时量留在栈顶、不写回内存，所以 `10 * I + T1` 与强度削弱后的"
      "“取 t3、t3 加 10 写回”步数相同。强度削弱和删除归纳变量在这台 VM 上不减少执行步数，"
      "收益只体现在乘除次数上，所以单独列这一栏。")
    titles = pass_titles()
    for lv in (1, 2):
        names = "、".join(f"{n}（{t}）" for n, t, min_level in titles if min_level <= lv)
        w(f"- **-O{lv}** 依次运行：{names}。")
    w("- -O1、-O2 生成 P-code 后，D 的后端还会做窥孔优化（`src/backend/backend.cpp`）：跳转到 JMP 的直接跳到终点、"
      "删除不可达指令、去掉加 0 和乘 1 这类恒等运算。它不写备注，表中 P-code 条数和执行步数包含它的效果；"
      "C 的 pass 一处没改、步数仍有变化的程序见第 6 节。")
    w()

    # 1. 合计
    def total(get) -> dict[str, int]:
        return {lv: sum(get(x, lv) for x in (programs if get in (g_quads, g_pcode) else runs)) for lv in LEVELS}

    def g_quads(p, lv): return p.quads[lv]
    def g_pcode(p, lv): return p.pcode[lv]
    def g_steps(r, lv): return r.steps[lv]
    def g_muldiv(r, lv): return r.muldiv[lv]

    w("## 1. 合计")
    w()
    rows = []
    for label, get in ((f"四元式条数（{len(programs)} 个程序）", g_quads), ("P-code 条数", g_pcode),
                       (f"执行步数（{n_inputs} 组输入）", g_steps), ("乘除次数", g_muldiv)):
        t = total(get)
        rows.append([label, t["-O0"], t["-O1"], t["-O2"], pct(t["-O0"], t["-O2"])])
    w(table(["指标", "-O0", "-O1", "-O2", "-O2 比 -O0"], rows))
    w()
    fewer = {lv: sum(r.steps[lv] < r.steps["-O0"] for r in runs) for lv in LEVELS[1:]}
    more = {lv: sum(r.steps[lv] > r.steps["-O0"] for r in runs) for lv in LEVELS[1:]}
    by_prog: dict[str, list[Run]] = {}
    for r in runs:
        by_prog.setdefault(r.program.rel, []).append(r)
    ratios = {lv: [sum(r.steps[lv] for r in rs) / sum(r.steps["-O0"] for r in rs) for rs in by_prog.values()]
              for lv in LEVELS[1:]}
    biggest = max(by_prog.items(), key=lambda kv: sum(r.steps["-O0"] for r in kv[1]))
    share = sum(r.steps["-O0"] for r in biggest[1]) * 100 / sum(r.steps["-O0"] for r in runs)
    w(f"执行步数的合计被少数长程序左右：`{biggest[0]}` 一个程序就占 -O0 总步数的 {share:.0f}%"
      f"（-O2 生效的 pass：{applied_text(biggest[1][0].program)}）。"
      "所以再按程序算一次：每个程序取各组输入步数之和，求 -O1、-O2 相对 -O0 的比值。")
    w()
    w(table(["每个程序的步数比值（相对 -O0）", "-O1", "-O2"],
            [["几何平均", *(f"{math.exp(statistics.fmean(math.log(x) for x in ratios[lv])):.3f}" for lv in LEVELS[1:])],
             ["中位数", *(f"{statistics.median(ratios[lv]):.3f}" for lv in LEVELS[1:])],
             ["最小（收益最大）", *(f"{min(ratios[lv]):.3f}" for lv in LEVELS[1:])],
             ["最大", *(f"{max(ratios[lv]):.3f}" for lv in LEVELS[1:])]]))
    w()
    w(table(["执行步数与 -O0 相比", "-O1", "-O2"],
            [["减少的输入组", fewer["-O1"], fewer["-O2"]],
             ["不变的输入组", n_inputs - fewer["-O1"] - more["-O1"], n_inputs - fewer["-O2"] - more["-O2"]],
             ["增加的输入组", more["-O1"], more["-O2"]]]))
    w()
    grew = [r for r in runs if r.peak["-O2"] > r.peak["-O0"]]
    if grew:
        w(f"峰值栈深：-O2 下有 {len(grew)} 组输入（{len({r.program.rel for r in grew})} 个程序）比 -O0 深，最多深 "
          f"{max(r.peak['-O2'] - r.peak['-O0'] for r in grew)} 个单元。优化后有的临时量要隔几条四元式再用"
          "（复用的公共子表达式、外提和递推出来的临时量、删掉赋值后保留下来的除法结果），"
          "后端不能再把它留在栈顶，要在活动记录里给它分配单元。")
    else:
        w("峰值栈深：-O2 下没有一组输入比 -O0 深。")
    w()

    # 2. 按目录
    w("## 2. 按用例目录")
    w()
    groups: dict[str, list[Run]] = {}
    for r in runs:
        groups.setdefault(r.program.rel.split("/")[0], []).append(r)
    rows = []
    for name, rs in sorted(groups.items()):
        s = {lv: sum(r.steps[lv] for r in rs) for lv in LEVELS}
        md = {lv: sum(r.muldiv[lv] for r in rs) for lv in LEVELS}
        rows.append([f"`{name}/`", len({r.program.rel for r in rs}), len(rs), s["-O0"], s["-O1"], s["-O2"],
                     pct(s["-O0"], s["-O2"]), md["-O0"], md["-O2"]])
    w(table(["目录", "程序", "输入组", "步数 -O0", "-O1", "-O2", "-O2 比 -O0", "乘除 -O0", "乘除 -O2"], rows))
    w()

    # 3. 各 pass
    w("## 3. 各 pass 的生效情况")
    w()
    w("“改动”是该 pass 报告“已优化”的备注条数（一条备注对应一处改写），“拒绝”是它报告“未优化”并说明原因的条数。")
    w()
    rows = []
    for name, title, min_level in titles:
        row: list[object] = [f"`{name}`", title]
        for lv in LEVELS[1:]:
            if int(lv[2]) < min_level:
                row += ["—", "—", "—"]
                continue
            row += [sum(1 for p in programs if p.applied[lv].get(name)),
                    sum(p.applied[lv].get(name, 0) for p in programs),
                    sum(p.missed[lv].get(name, 0) for p in programs)]
        rows.append(row)
    w(table(["pass", "内容", "-O1 生效程序", "-O1 改动", "-O1 拒绝", "-O2 生效程序", "-O2 改动", "-O2 拒绝"], rows,
            "llrrrrrr"))
    w()

    # 4. 收益最大
    w("## 4. -O2 执行步数减少最多的 10 组输入（按减少的步数排）")
    w()
    best = sorted((r for r in runs if r.steps["-O2"] < r.steps["-O0"]),
                  key=lambda r: (r.steps["-O2"] - r.steps["-O0"], r.program.rel))[:10]
    w(table(["用例", "输入", "步数 -O0", "-O2", "变化", "乘除 -O0", "-O2", "-O2 生效的 pass"],
            [[f"`{r.program.rel}`", show_input(r.input), r.steps["-O0"], r.steps["-O2"],
              pct(r.steps["-O0"], r.steps["-O2"]), r.muldiv["-O0"], r.muldiv["-O2"], applied_text(r.program)]
             for r in best], "llrrrrrl"))
    w()

    # 5. 变差
    worse = [r for r in runs if r.steps["-O2"] > r.steps["-O0"] or r.steps["-O1"] > r.steps["-O0"]]
    w("## 5. 执行步数增加的输入组")
    w()
    if worse:
        w("目前有两种原因，都来自循环优化：")
        w()
        w("- 代码外提把不变运算、强度削弱把同族归纳变量的初值放到循环前的前置结点，每进入一次循环多算 2–4 步。"
          "循环一轮都不执行时（如 `licm_zero_iterations` 输入 5 0、`iv_odd_neq` 输入 100）这几步白算；"
          "循环执行了，乘法换成加法在这台 VM 上也省不回来（见开头“乘除次数”的说明）。")
        w("- 变量离开循环后还要用时（如 `iv_live_after`），强度削弱要新开临时量递推，原处多一条复写，每轮多 2 步。")
        w()
        w(table(["用例", "输入", "步数 -O0 / -O1 / -O2", "-O2 生效的 pass"],
                [[f"`{r.program.rel}`", show_input(r.input), three(r.steps), applied_text(r.program)]
                 for r in worse], "llrl"))
        other = [r for r in worse if not {"licm", "iv"} & set(r.program.applied["-O2"])]
        if other:
            w()
            w("**下面几组没有做循环优化，步数却增加了，原因待查：** "
              + "、".join(f"`{r.program.rel}` 输入 {show_input(r.input)}" for r in other) + "。")
    else:
        w("没有。")
    w()

    # 6. 无收益
    w("## 6. 无收益")
    w()
    flat = [r for r in runs if r.steps["-O2"] == r.steps["-O0"]]
    flat_programs = sorted({r.program.rel for r in flat})
    untouched = [p for p in programs if p.quads["-O2"] == p.quads["-O0"] and not p.applied["-O2"]]
    peephole = [p for p in untouched
                if sum(r.steps["-O2"] for r in by_prog[p.rel]) != sum(r.steps["-O0"] for r in by_prog[p.rel])]
    refuse = [p for p in untouched if p.title.startswith("必须拒绝")]
    plain = [p for p in untouched if not p.title.startswith("必须拒绝")]
    w(f"{len(flat)} 组输入（涉及 {len(flat_programs)} 个程序）在 -O2 下执行步数与 -O0 相同。"
      f"其中 {len(untouched)} 个程序 C 的 pass 一处都没改（四元式相同、没有“已优化”备注）；"
      "其余程序改了代码，但改动不在这组输入实际走到的路径上，"
      "或是步数相同的替换（如乘法换加法）。")
    w()
    if refuse:
        w(f"一处都没改的程序中，{len(refuse)} 个是专门检验“必须拒绝”的用例，本来就不该改："
          + "、".join(f"`{p.rel}`" for p in refuse) + "。")
        w()
    if plain:
        w(f"另外 {len(plain)} 个程序四元式上没有可做的优化，多是递归、读入后直接输出，"
          "或循环里只有加减（如累加、辗转相除），没有可外提的不变运算和与归纳变量成线性关系的乘法："
          + "、".join(f"`{p.rel}`" for p in plain) + "。")
    if peephole:
        w()
        w(f"C 的 pass 一处没改、执行步数却有变化的 {len(peephole)} 个程序，变化全部来自后端窥孔："
          + "、".join(f"`{p.rel}`（{sum(r.steps['-O0'] for r in by_prog[p.rel])} → "
                     f"{sum(r.steps['-O2'] for r in by_prog[p.rel])}）" for p in peephole) + "。")
    w()

    # 7. 明细
    w("## 7. 明细")
    w()
    w("每个程序一行，执行步数和乘除次数取各组输入之和；三个数依次是 -O0 / -O1 / -O2。每组输入的数字见同目录 `opt-gain.csv`。")
    w()
    rows = []
    for p in programs:
        rs = by_prog[p.rel]
        s = {lv: sum(r.steps[lv] for r in rs) for lv in LEVELS}
        md = {lv: sum(r.muldiv[lv] for r in rs) for lv in LEVELS}
        rows.append([f"`{p.rel}`", len(rs), three(p.quads), three(p.pcode), three(s), pct(s["-O0"], s["-O2"]),
                     three(md), applied_text(p)])
    w(table(["用例", "输入组", "四元式", "P-code", "执行步数", "-O2 比 -O0", "乘除次数", "-O2 生效的 pass"], rows,
            "lrrrrrrl"))

    if bad:
        w()
        w("## 核对问题")
        w()
        for r in bad:
            for p in r.problems:
                w(f"- `{r.program.rel}` 第 {r.index + 1} 组输入：{p}")
    return out.getvalue()


def render_csv(runs: list[Run]) -> str:
    out = io.StringIO()
    wr = csv.writer(out, lineterminator="\n")
    head = ["case", "run", "input"]
    for lv in LEVELS:
        head += [f"quads{lv}", f"pcode{lv}", f"steps{lv}", f"muldiv{lv}", f"peak{lv}"]
    wr.writerow(head + ["applied-O1", "applied-O2"])
    for r in runs:
        row: list[object] = [r.program.rel, r.index + 1, " ".join(r.input.split())]
        for lv in LEVELS:
            row += [r.program.quads[lv], r.program.pcode[lv], r.steps[lv], r.muldiv[lv], r.peak[lv]]
        row += [" ".join(f"{k}:{v}" for k, v in sorted(r.program.applied[lv].items())) for lv in LEVELS[1:]]
        wr.writerow(row)
    return out.getvalue()


def main() -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--pl0", required=True, help="pl0 可执行文件")
    ap.add_argument("-k", dest="keyword", help="只跑路径包含该子串的用例")
    ap.add_argument("--out-dir", type=Path, default=ROOT / "docs" / "report" / "C" / "evidence")
    ap.add_argument("--timeout", type=float, default=600.0, help="每条 pl0 命令的时限（秒），trace 长程序较慢")
    ap.add_argument("-j", "--jobs", type=int, default=os.cpu_count() or 4)
    opts = ap.parse_args()

    pl0 = Pl0(str(Path(opts.pl0).resolve()), opts.timeout)
    programs = load_programs(opts.keyword)
    if not programs:
        print("没有符合条件的用例")
        return 1
    runs = [Run(p, i, r.get("input", ""), normalize(r.get("output", ""))) for p in programs
            for i, r in enumerate(p.runs)]
    with ThreadPoolExecutor(max_workers=opts.jobs) as pool:
        list(pool.map(lambda p: measure_program(pl0, p), programs))
        list(pool.map(lambda r: measure_run(pl0, r), runs))

    shown = "python tools/opt/gain_table.py --pl0 <pl0 可执行文件>" + (f" -k {opts.keyword}" if opts.keyword else "")
    opts.out_dir.mkdir(parents=True, exist_ok=True)
    (opts.out_dir / "opt-gain.md").write_bytes(render_markdown(programs, runs, shown).encode("utf-8"))
    (opts.out_dir / "opt-gain.csv").write_bytes(render_csv(runs).encode("utf-8"))

    bad = [r for r in runs if r.problems]
    for r in bad:
        for p in r.problems:
            print(f"[不一致] {r.program.rel} 第 {r.index + 1} 组输入：{p}")
    steps = {lv: sum(r.steps[lv] for r in runs) for lv in LEVELS}
    print(f"{len(programs)} 个程序、{len(runs)} 组输入；执行步数 -O0/-O1/-O2 = {three(steps)}"
          f"（-O2 {pct(steps['-O0'], steps['-O2'])}）；核对不通过 {len(bad)} 组")
    print(f"已写 {opts.out_dir / 'opt-gain.md'} 与 opt-gain.csv")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
