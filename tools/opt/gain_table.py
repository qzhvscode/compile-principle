#!/usr/bin/env python3
"""
程序名：gain_table.py
所属模块：代码优化——收益统计（C 负责）
功能：对 tests/cases 里的用例分别用 -O0 / -O1 / -O2 编译运行，统计四元式条数、P-code 条数、
      执行步数、乘除次数、峰值栈深和各个 pass 的生效次数，生成报告用的优化收益表。
      只写实测结果，没有收益的如实写“无收益”。
对应课件：无（统计工具）
主要函数：main             读用例、并行测量、写表格
          measure_program  测一个程序的四元式条数和 P-code 条数
          measure_run      测一组输入的执行步数、乘除次数、峰值栈深和备注
          render_markdown  生成 opt-gain.md
          render_csv       生成 opt-gain.csv
输入：tests/cases 下 status 为 active、期望正常运行的用例；pl0 可执行文件
输出：docs/report/C/evidence/opt-gain.md 和 opt-gain.csv；
      三个级别的输出和期望不一致、或 trace 步数和 run 报告的不一致时，退出码为 1
作者：刘通良（C）    日期：2026-12-14
"""

import argparse
import csv
import io
import json
import math
import os
import re
import statistics
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]  # 仓库根目录
CASES = ROOT / "tests" / "cases"
LEVELS = ("-O0", "-O1", "-O2")
MULDIV = {"OPR 0,4": "乘", "OPR 0,5": "除", "OPR 0,7": "取模"}  # 乘、除、取模指令
TRACE_OP = re.compile(r"^step=\d+ PC=\d+ B=-?\d+ T=-?\d+ (\w+ -?\d+,-?\d+)")  # trace 的一行，取出指令

USAGE = """生成 -O0 / -O1 / -O2 优化收益表（合规 C20；实现方案 §8 末段：只写实测结果，没有收益的如实写“无收益”）。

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


class Program:
    """一个用例程序，以及在三个级别下测出来的数。"""

    def __init__(self, rel, title, source, args, runs):
        self.rel = rel        # tests/cases 下的相对路径
        self.title = title
        self.source = source  # 源程序路径
        self.args = args      # 命令行参数（去掉了 -O 选项）
        self.runs = runs      # meta.json 里的各组输入
        self.quads = {}       # 级别 → 四元式条数
        self.pcode = {}       # 级别 → P-code 条数
        self.applied = {}     # 级别 → {pass 名 → “已优化”备注条数}
        self.missed = {}      # 级别 → {pass 名 → “未优化”备注条数}


class Run:
    """一个程序的一组输入，以及在三个级别下测出来的数。"""

    def __init__(self, program, index, input_text, expected):
        self.program = program
        self.index = index        # 第几组输入（从 0 开始）
        self.input = input_text
        self.expected = expected  # 期望输出的行
        self.output = {}          # 级别 → 实际输出的行
        self.steps = {}           # 级别 → 执行步数
        self.muldiv = {}          # 级别 → 乘除次数
        self.peak = {}            # 级别 → 峰值栈深
        self.problems = []        # 核对不通过的说明


def normalize(text):
    """把输出文本切成行：统一换行符，去掉首尾空行和每行末尾的空格。全是空白时返回空列表。"""
    if not text.strip():
        return []
    lines = []
    for line in text.replace("\r\n", "\n").strip("\n").split("\n"):
        lines.append(line.rstrip())
    return lines


def load_programs(keyword):
    """读出所有 status 为 active、期望正常运行的 PL/0 用例（C− 用例跳过）；keyword 不为空时只要路径含它的。"""
    programs = []
    for meta_path in sorted(CASES.rglob("meta.json")):
        rel = meta_path.parent.relative_to(CASES).as_posix()
        if keyword and keyword not in rel:
            continue
        meta = json.loads(meta_path.read_text(encoding="utf-8"))
        source_name = meta.get("source", "prog.pl0")
        if meta.get("lang") == "cminus" or source_name.endswith(".cm"):  # C− 程序不统计
            continue
        if meta.get("status") != "active" or meta.get("expect", "run") != "run":
            continue
        args = []
        for a in meta.get("args", []):
            if not re.fullmatch(r"-O\d", a):  # 优化级别由本脚本指定，去掉用例自己写的
                args.append(a)
        runs = meta.get("runs") or [{"input": "", "output": ""}]
        source = meta_path.parent / source_name
        programs.append(Program(rel, meta.get("title", ""), source, args, runs))
    return programs


class Pl0:
    """调用 pl0 可执行文件。"""

    def __init__(self, exe, timeout):
        self.exe = exe
        self.timeout = timeout

    def run(self, args, stdin=""):
        """运行 pl0 args...，返回 subprocess 的结果（含退出码、标准输出、标准错误）。"""
        return subprocess.run([self.exe] + args, input=stdin, capture_output=True, text=True,
                              encoding="utf-8", errors="replace", timeout=self.timeout)


def measure_program(pl0, prog):
    """测一个程序在三个级别下的四元式条数和 P-code 条数。"""
    for level in LEVELS:
        dump = pl0.run(["dump", str(prog.source)] + prog.args + [level, "--what=opt_quad", "--json"])
        count = 0
        for proc in json.loads(dump.stdout)["opt_quad"]:  # 各过程的四元式条数加起来
            count += len(proc["code"])
        prog.quads[level] = count
        build = pl0.run(["build", str(prog.source)] + prog.args + [level])
        count = 0
        for line in build.stdout.splitlines():
            if line.strip() and not line.startswith("."):  # 以 . 开头的是说明行，不是指令
                count += 1
        prog.pcode[level] = count


def measure_run(pl0, run):
    """测一组输入。超时的话记下问题，没测到的数填 0，表格照样能生成。"""
    try:
        measure_run_levels(pl0, run)
    except subprocess.TimeoutExpired as e:
        command = ""
        for part in e.cmd[1:2]:  # 只显示子命令，如 run、trace
            command += str(part)
        run.problems.append(f"超时（{e.timeout:.0f} 秒）：{command}")
        for level in LEVELS:
            run.steps.setdefault(level, 0)
            run.muldiv.setdefault(level, 0)
            run.peak.setdefault(level, 0)
            run.program.applied.setdefault(level, {})
            run.program.missed.setdefault(level, {})


def measure_run_levels(pl0, run):
    """
    函数：measure_run_levels
    功能：测一组输入在三个级别下的执行步数、乘除次数、峰值栈深，统计备注
    输入：pl0 调用 pl0 的对象；run 一组输入
    输出：填好 run 的各项；第一组输入时还填好所属程序的 applied、missed
    实现思想：pl0 run --json --remarks 的标准输出最后一行是运行报告（输出、步数、峰值栈深），
              标准错误第一行是备注；再跑一遍 pl0 trace，数轨迹里执行的乘除指令，
              顺便核对轨迹的步数和运行报告的一样
    """
    prog = run.program
    for level in LEVELS:
        p = pl0.run(["run", str(prog.source)] + prog.args + [level, "--json", "--remarks"], stdin=run.input)
        report = json.loads(p.stdout.strip().splitlines()[-1])
        outputs = []
        for v in report["output"]:
            outputs.append(str(v))
        run.output[level] = outputs
        run.steps[level] = report["steps"]
        run.peak[level] = report["peakStack"]
        if run.index == 0:  # 备注和输入无关，只在第一组输入时统计
            remarks = json.loads(p.stderr.strip().splitlines()[0])["remarks"]
            prog.applied[level] = {}
            prog.missed[level] = {}
            for r in remarks:
                if r["kind"] == "applied":
                    bucket = prog.applied[level]
                else:
                    bucket = prog.missed[level]
                bucket[r["pass"]] = bucket.get(r["pass"], 0) + 1
        if p.returncode != 0 or run.output[level] != run.expected:
            run.problems.append(f"{level} 退出码 {p.returncode}、输出 {run.output[level]}，期望 {run.expected}")
        t = pl0.run(["trace", str(prog.source)] + prog.args + [level], stdin=run.input)  # 轨迹写在标准错误
        steps = 0
        muldiv = 0
        for line in t.stderr.splitlines():
            m = TRACE_OP.match(line)
            if m:
                steps += 1
                if m.group(1) in MULDIV:
                    muldiv += 1
        run.muldiv[level] = muldiv
        if steps != run.steps[level]:
            run.problems.append(f"{level} trace 数出 {steps} 步，run 报告 {run.steps[level]} 步")


# ---------- 生成表格用的小函数 ----------

def pass_titles():
    """从 pass_manager.cpp 读出每个 pass 的名字、中文说明和最低级别，这样两边写法不会不一致。
    返回 [(名字, 说明, 最低级别), ...]。"""
    text = (ROOT / "src" / "opt" / "pass_manager.cpp").read_text(encoding="utf-8")
    titles = []
    for m in re.findall(r'Pass\{"(\w+)", "([^"]+)", (\d)', text):
        titles.append((m[0], m[1], int(m[2])))
    return titles


def pct(before, after):
    """变化的百分比，如 -12.5%。"""
    if before == after:
        return "0"
    if before == 0:
        return "—"
    return f"{(after - before) * 100 / before:+.1f}%"


def table(header, rows, align=""):
    """生成 Markdown 表格。align 每列一个字母：l 左对齐，r 右对齐；默认第一列左对齐，其余右对齐。"""
    if not align:
        align = "l" + "r" * (len(header) - 1)
    marks = []
    for a in align:
        if a == "r":
            marks.append("---:")
        else:
            marks.append("---")
    lines = ["| " + " | ".join(header) + " |", "|" + "|".join(marks) + "|"]
    for row in rows:
        cells = []
        for c in row:
            cells.append(str(c))
        lines.append("| " + " | ".join(cells) + " |")
    return "\n".join(lines)


def show_input(text):
    """在表格里显示输入：空白合成一个空格，太长的截断。"""
    text = " ".join(text.split())
    if not text:
        return "（无）"
    if len(text) <= 24:
        return text
    return text[:22] + "…"


def applied_text(prog, level="-O2"):
    """这个程序在 level 下生效的 pass，如“local 3、licm 1”，按 pass 的顺序排；一个都没有时写“—”。"""
    got = prog.applied.get(level, {})
    parts = []
    for name, _title, _min_level in pass_titles():
        if name in got:
            parts.append(f"{name} {got[name]}")
    if not parts:
        return "—"
    return "、".join(parts)


def three(d):
    """把三个级别的数写成“a / b / c”。"""
    parts = []
    for level in LEVELS:
        parts.append(str(d[level]))
    return " / ".join(parts)


def sum_by_level(dicts):
    """dicts 里每个都是“级别 → 数”，按级别分别加起来。"""
    total = {}
    for level in LEVELS:
        total[level] = 0
        for d in dicts:
            total[level] += d[level]
    return total


def runs_sum(runs, attr):
    """把几组输入的某一项（steps 或 muldiv）按级别加起来。"""
    dicts = []
    for r in runs:
        dicts.append(getattr(r, attr))
    return sum_by_level(dicts)


def gain_key(r):
    """第 4 节的排序依据：步数减少得越多越靠前，一样时按用例路径。"""
    return (r.steps["-O2"] - r.steps["-O0"], r.program.rel)


def rel_list(programs):
    """把程序路径写成“`a`、`b`”。"""
    parts = []
    for p in programs:
        parts.append(f"`{p.rel}`")
    return "、".join(parts)


def render_markdown(programs, runs, argv):
    """
    函数：render_markdown
    功能：生成 opt-gain.md 的内容
    输入：programs 全部程序；runs 全部输入组；argv 写在表头的生成命令
    输出：Markdown 文本
    实现思想：分 7 节：合计、按目录、各 pass、收益最大的 10 组、步数增加的、无收益的、明细。
              每一行先放进 lines 列表，最后用换行连起来
    """
    lines = []
    n_inputs = len(runs)
    lines.append("# 优化收益表（-O0 / -O1 / -O2）")
    lines.append("")
    lines.append(f"> 由 `{argv}` 生成，不要手改。改了优化器或用例后重新运行即可。")
    lines.append("")
    lines.append(f"数据来自 `tests/cases` 中 status 为 active、期望正常运行的 {len(programs)} 个程序，共 {n_inputs} 组输入，"
                 "全部是实测值（实现方案 §8 末段、合规 C20）。")
    bad = []
    for r in runs:
        if r.problems:
            bad.append(r)
    if bad:
        lines.append(f"**有 {len(bad)} 组输入核对不通过，见文末“核对问题”，下面的数字不能用。**")
    else:
        lines.append("三个级别的输出都与用例期望一致；trace 逐条数出的步数与 `run --json` 报告的 steps 一致。")
    lines.append("")
    lines.append("- **四元式条数**：`pl0 dump --what=opt_quad`，各过程之和。**P-code 条数**：`pl0 build` 生成的指令条数。")
    lines.append("- **执行步数**：VM 实际执行的指令条数，与机器快慢无关，所以不用秒表计时。")
    lines.append("- **乘除次数**：trace 中实际执行的乘、除、取模指令条数。VM 里乘法和加法各算一步，"
                 "而且后端把只用一次的临时量留在栈顶、不写回内存，所以 `10 * I + T1` 与强度削弱后的"
                 "“取 t3、t3 加 10 写回”步数相同。强度削弱和删除归纳变量在这台 VM 上不减少执行步数，"
                 "收益只体现在乘除次数上，所以单独列这一栏。")
    titles = pass_titles()
    for lv in (1, 2):
        names = []
        for n, t, min_level in titles:
            if min_level <= lv:
                names.append(f"{n}（{t}）")
        lines.append(f"- **-O{lv}** 依次运行：{'、'.join(names)}。")
    lines.append("- -O1、-O2 生成 P-code 后，D 的后端还会做窥孔优化（`src/backend/backend.cpp`）：跳转到 JMP 的直接跳到终点、"
                 "删除不可达指令、去掉加 0 和乘 1 这类恒等运算。它不写备注，表中 P-code 条数和执行步数包含它的效果；"
                 "C 的 pass 一处没改、步数仍有变化的程序见第 6 节。")
    lines.append("")

    # ---------- 1. 合计 ----------
    lines.append("## 1. 合计")
    lines.append("")
    quads_list = []
    pcode_list = []
    for p in programs:
        quads_list.append(p.quads)
        pcode_list.append(p.pcode)
    totals = [
        (f"四元式条数（{len(programs)} 个程序）", sum_by_level(quads_list)),
        ("P-code 条数", sum_by_level(pcode_list)),
        (f"执行步数（{n_inputs} 组输入）", runs_sum(runs, "steps")),
        ("乘除次数", runs_sum(runs, "muldiv")),
    ]
    rows = []
    for label, t in totals:
        rows.append([label, t["-O0"], t["-O1"], t["-O2"], pct(t["-O0"], t["-O2"])])
    lines.append(table(["指标", "-O0", "-O1", "-O2", "-O2 比 -O0"], rows))
    lines.append("")

    # 和 -O0 比，步数减少、增加的输入组各有多少
    fewer = {}
    more = {}
    for lv in LEVELS[1:]:
        fewer[lv] = 0
        more[lv] = 0
        for r in runs:
            if r.steps[lv] < r.steps["-O0"]:
                fewer[lv] += 1
            if r.steps[lv] > r.steps["-O0"]:
                more[lv] += 1
    # 按程序分组
    by_prog = {}
    for r in runs:
        if r.program.rel not in by_prog:
            by_prog[r.program.rel] = []
        by_prog[r.program.rel].append(r)
    # 每个程序的步数比值（各组输入之和相比）
    ratios = {}
    for lv in LEVELS[1:]:
        ratios[lv] = []
        for rs in by_prog.values():
            s = runs_sum(rs, "steps")
            ratios[lv].append(s[lv] / s["-O0"])
    # -O0 步数最多的程序
    biggest_rel = None
    biggest_runs = None
    biggest_steps = 0
    for rel, rs in by_prog.items():
        s = runs_sum(rs, "steps")["-O0"]
        if biggest_runs is None or s > biggest_steps:
            biggest_rel = rel
            biggest_runs = rs
            biggest_steps = s
    share = biggest_steps * 100 / runs_sum(runs, "steps")["-O0"]
    lines.append(f"执行步数的合计被少数长程序左右：`{biggest_rel}` 一个程序就占 -O0 总步数的 {share:.0f}%"
                 f"（-O2 生效的 pass：{applied_text(biggest_runs[0].program)}）。"
                 "所以再按程序算一次：每个程序取各组输入步数之和，求 -O1、-O2 相对 -O0 的比值。")
    lines.append("")
    geo_row = ["几何平均"]
    median_row = ["中位数"]
    min_row = ["最小（收益最大）"]
    max_row = ["最大"]
    for lv in LEVELS[1:]:
        logs = []
        for x in ratios[lv]:
            logs.append(math.log(x))
        geo_row.append(f"{math.exp(statistics.fmean(logs)):.3f}")  # 几何平均 = exp(对数的平均)
        median_row.append(f"{statistics.median(ratios[lv]):.3f}")
        min_row.append(f"{min(ratios[lv]):.3f}")
        max_row.append(f"{max(ratios[lv]):.3f}")
    lines.append(table(["每个程序的步数比值（相对 -O0）", "-O1", "-O2"], [geo_row, median_row, min_row, max_row]))
    lines.append("")
    lines.append(table(["执行步数与 -O0 相比", "-O1", "-O2"],
                       [["减少的输入组", fewer["-O1"], fewer["-O2"]],
                        ["不变的输入组", n_inputs - fewer["-O1"] - more["-O1"], n_inputs - fewer["-O2"] - more["-O2"]],
                        ["增加的输入组", more["-O1"], more["-O2"]]]))
    lines.append("")
    # 峰值栈深变深的输入组
    grew = []
    grew_programs = set()
    deepest = 0
    for r in runs:
        if r.peak["-O2"] > r.peak["-O0"]:
            grew.append(r)
            grew_programs.add(r.program.rel)
            deepest = max(deepest, r.peak["-O2"] - r.peak["-O0"])
    if grew:
        lines.append(f"峰值栈深：-O2 下有 {len(grew)} 组输入（{len(grew_programs)} 个程序）比 -O0 深，最多深 "
                     f"{deepest} 个单元。优化后有的临时量要隔几条四元式再用"
                     "（复用的公共子表达式、外提和递推出来的临时量、删掉赋值后保留下来的除法结果），"
                     "后端不能再把它留在栈顶，要在活动记录里给它分配单元。")
    else:
        lines.append("峰值栈深：-O2 下没有一组输入比 -O0 深。")
    lines.append("")

    # ---------- 2. 按目录 ----------
    lines.append("## 2. 按用例目录")
    lines.append("")
    groups = {}
    for r in runs:
        name = r.program.rel.split("/")[0]  # 第一级目录，如 opt
        if name not in groups:
            groups[name] = []
        groups[name].append(r)
    rows = []
    for name in sorted(groups.keys()):
        rs = groups[name]
        s = runs_sum(rs, "steps")
        md = runs_sum(rs, "muldiv")
        group_programs = set()
        for r in rs:
            group_programs.add(r.program.rel)
        rows.append([f"`{name}/`", len(group_programs), len(rs), s["-O0"], s["-O1"], s["-O2"],
                     pct(s["-O0"], s["-O2"]), md["-O0"], md["-O2"]])
    lines.append(table(["目录", "程序", "输入组", "步数 -O0", "-O1", "-O2", "-O2 比 -O0", "乘除 -O0", "乘除 -O2"], rows))
    lines.append("")

    # ---------- 3. 各 pass ----------
    lines.append("## 3. 各 pass 的生效情况")
    lines.append("")
    lines.append("“改动”是该 pass 报告“已优化”的备注条数（一条备注对应一处改写），“拒绝”是它报告“未优化”并说明原因的条数。")
    lines.append("")
    rows = []
    for name, title, min_level in titles:
        row = [f"`{name}`", title]
        for lv in LEVELS[1:]:
            if int(lv[2]) < min_level:  # 这个级别不运行这个 pass
                row += ["—", "—", "—"]
                continue
            n_programs = 0
            n_applied = 0
            n_missed = 0
            for p in programs:
                if p.applied[lv].get(name, 0) > 0:
                    n_programs += 1
                n_applied += p.applied[lv].get(name, 0)
                n_missed += p.missed[lv].get(name, 0)
            row += [n_programs, n_applied, n_missed]
        rows.append(row)
    lines.append(table(["pass", "内容", "-O1 生效程序", "-O1 改动", "-O1 拒绝", "-O2 生效程序", "-O2 改动", "-O2 拒绝"],
                       rows, "llrrrrrr"))
    lines.append("")

    # ---------- 4. 收益最大 ----------
    lines.append("## 4. -O2 执行步数减少最多的 10 组输入（按减少的步数排）")
    lines.append("")
    better = []
    for r in runs:
        if r.steps["-O2"] < r.steps["-O0"]:
            better.append(r)
    best = sorted(better, key=gain_key)[:10]
    rows = []
    for r in best:
        rows.append([f"`{r.program.rel}`", show_input(r.input), r.steps["-O0"], r.steps["-O2"],
                     pct(r.steps["-O0"], r.steps["-O2"]), r.muldiv["-O0"], r.muldiv["-O2"], applied_text(r.program)])
    lines.append(table(["用例", "输入", "步数 -O0", "-O2", "变化", "乘除 -O0", "-O2", "-O2 生效的 pass"], rows,
                       "llrrrrrl"))
    lines.append("")

    # ---------- 5. 变差 ----------
    worse = []
    for r in runs:
        if r.steps["-O2"] > r.steps["-O0"] or r.steps["-O1"] > r.steps["-O0"]:
            worse.append(r)
    lines.append("## 5. 执行步数增加的输入组")
    lines.append("")
    if worse:
        lines.append("目前有两种原因，都来自循环优化：")
        lines.append("")
        lines.append("- 代码外提把不变运算、强度削弱把同族归纳变量的初值放到循环前的前置结点，每进入一次循环多算 2–4 步。"
                     "循环一轮都不执行时（如 `licm_zero_iterations` 输入 5 0、`iv_odd_neq` 输入 100）这几步白算；"
                     "循环执行了，乘法换成加法在这台 VM 上也省不回来（见开头“乘除次数”的说明）。")
        lines.append("- 变量离开循环后还要用时（如 `iv_live_after`），强度削弱要新开临时量递推，原处多一条复写，每轮多 2 步。")
        lines.append("")
        rows = []
        for r in worse:
            rows.append([f"`{r.program.rel}`", show_input(r.input), three(r.steps), applied_text(r.program)])
        lines.append(table(["用例", "输入", "步数 -O0 / -O1 / -O2", "-O2 生效的 pass"], rows, "llrl"))
        # 没做循环优化、步数却增加了的
        other = []
        for r in worse:
            applied = r.program.applied["-O2"]
            if "licm" not in applied and "iv" not in applied:
                other.append(f"`{r.program.rel}` 输入 {show_input(r.input)}")
        if other:
            lines.append("")
            lines.append("**下面几组没有做循环优化，步数却增加了，原因待查：** " + "、".join(other) + "。")
    else:
        lines.append("没有。")
    lines.append("")

    # ---------- 6. 无收益 ----------
    lines.append("## 6. 无收益")
    lines.append("")
    flat = []
    flat_programs = set()
    for r in runs:
        if r.steps["-O2"] == r.steps["-O0"]:
            flat.append(r)
            flat_programs.add(r.program.rel)
    untouched = []  # C 的 pass 一处都没改的程序
    for p in programs:
        if p.quads["-O2"] == p.quads["-O0"] and not p.applied["-O2"]:
            untouched.append(p)
    peephole = []   # 其中步数还是变了的（后端窥孔的效果）
    refuse = []     # 其中专门检验“必须拒绝”的
    plain = []      # 其余的
    for p in untouched:
        s = runs_sum(by_prog[p.rel], "steps")
        if s["-O2"] != s["-O0"]:
            peephole.append(p)
        if p.title.startswith("必须拒绝"):
            refuse.append(p)
        else:
            plain.append(p)
    lines.append(f"{len(flat)} 组输入（涉及 {len(flat_programs)} 个程序）在 -O2 下执行步数与 -O0 相同。"
                 f"其中 {len(untouched)} 个程序 C 的 pass 一处都没改（四元式相同、没有“已优化”备注）；"
                 "其余程序改了代码，但改动不在这组输入实际走到的路径上，"
                 "或是步数相同的替换（如乘法换加法）。")
    lines.append("")
    if refuse:
        lines.append(f"一处都没改的程序中，{len(refuse)} 个是专门检验“必须拒绝”的用例，本来就不该改："
                     + rel_list(refuse) + "。")
        lines.append("")
    if plain:
        lines.append(f"另外 {len(plain)} 个程序四元式上没有可做的优化，多是递归、读入后直接输出，"
                     "或循环里只有加减（如累加、辗转相除），没有可外提的不变运算和与归纳变量成线性关系的乘法："
                     + rel_list(plain) + "。")
    if peephole:
        parts = []
        for p in peephole:
            s = runs_sum(by_prog[p.rel], "steps")
            parts.append(f"`{p.rel}`（{s['-O0']} → {s['-O2']}）")
        lines.append("")
        lines.append(f"C 的 pass 一处没改、执行步数却有变化的 {len(peephole)} 个程序，变化全部来自后端窥孔："
                     + "、".join(parts) + "。")
    lines.append("")

    # ---------- 7. 明细 ----------
    lines.append("## 7. 明细")
    lines.append("")
    lines.append("每个程序一行，执行步数和乘除次数取各组输入之和；三个数依次是 -O0 / -O1 / -O2。每组输入的数字见同目录 `opt-gain.csv`。")
    lines.append("")
    rows = []
    for p in programs:
        rs = by_prog[p.rel]
        s = runs_sum(rs, "steps")
        md = runs_sum(rs, "muldiv")
        rows.append([f"`{p.rel}`", len(rs), three(p.quads), three(p.pcode), three(s), pct(s["-O0"], s["-O2"]),
                     three(md), applied_text(p)])
    lines.append(table(["用例", "输入组", "四元式", "P-code", "执行步数", "-O2 比 -O0", "乘除次数", "-O2 生效的 pass"],
                       rows, "lrrrrrrl"))

    if bad:
        lines.append("")
        lines.append("## 核对问题")
        lines.append("")
        for r in bad:
            for p in r.problems:
                lines.append(f"- `{r.program.rel}` 第 {r.index + 1} 组输入：{p}")
    return "\n".join(lines) + "\n"


def render_csv(runs):
    """生成 opt-gain.csv：每组输入一行，三个级别的各项数字都列出来。"""
    out = io.StringIO()
    wr = csv.writer(out, lineterminator="\n")
    head = ["case", "run", "input"]
    for lv in LEVELS:
        head += [f"quads{lv}", f"pcode{lv}", f"steps{lv}", f"muldiv{lv}", f"peak{lv}"]
    wr.writerow(head + ["applied-O1", "applied-O2"])
    for r in runs:
        row = [r.program.rel, r.index + 1, " ".join(r.input.split())]
        for lv in LEVELS:
            row += [r.program.quads[lv], r.program.pcode[lv], r.steps[lv], r.muldiv[lv], r.peak[lv]]
        for lv in LEVELS[1:]:
            parts = []
            for name in sorted(r.program.applied[lv].keys()):
                parts.append(f"{name}:{r.program.applied[lv][name]}")
            row.append(" ".join(parts))
        wr.writerow(row)
    return out.getvalue()


def main():
    """
    函数：main
    功能：读用例、测量、写表格
    输出：退出码：有核对不通过的输入组时为 1
    实现思想：每次调用 pl0 都是独立的进程，互不影响，所以用线程池同时跑好几个，
              trace 长程序很慢，并行能省很多时间。先测完所有程序，再测所有输入组
    """
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=USAGE, formatter_class=argparse.RawDescriptionHelpFormatter)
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
    runs = []
    for p in programs:
        for i in range(len(p.runs)):
            r = p.runs[i]
            runs.append(Run(p, i, r.get("input", ""), normalize(r.get("output", ""))))
    with ThreadPoolExecutor(max_workers=opts.jobs) as pool:
        jobs = []
        for p in programs:
            jobs.append(pool.submit(measure_program, pl0, p))
        for job in jobs:
            job.result()  # 等它做完；出了异常会在这里抛出来
        jobs = []
        for r in runs:
            jobs.append(pool.submit(measure_run, pl0, r))
        for job in jobs:
            job.result()

    shown = "python tools/opt/gain_table.py --pl0 <pl0 可执行文件>"
    if opts.keyword:
        shown += f" -k {opts.keyword}"
    opts.out_dir.mkdir(parents=True, exist_ok=True)
    (opts.out_dir / "opt-gain.md").write_bytes(render_markdown(programs, runs, shown).encode("utf-8"))
    (opts.out_dir / "opt-gain.csv").write_bytes(render_csv(runs).encode("utf-8"))

    bad = []
    for r in runs:
        if r.problems:
            bad.append(r)
    for r in bad:
        for p in r.problems:
            print(f"[不一致] {r.program.rel} 第 {r.index + 1} 组输入：{p}")
    steps = runs_sum(runs, "steps")
    print(f"{len(programs)} 个程序、{len(runs)} 组输入；执行步数 -O0/-O1/-O2 = {three(steps)}"
          f"（-O2 {pct(steps['-O0'], steps['-O2'])}）；核对不通过 {len(bad)} 组")
    print(f"已写 {opts.out_dir / 'opt-gain.md'} 与 opt-gain.csv")
    if bad:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
