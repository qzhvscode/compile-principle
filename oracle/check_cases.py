#!/usr/bin/env python3
"""
程序名：check_cases.py
所属模块：正确性验证（C 负责）
功能：用参考解释器核对 tests/cases 里每个用例的期望；给出 C++ 编译器时，
      再把它在 -O0 / -O1 / -O2 下的运行结果和参考解释器比较（三方差分）。
对应课件：无（验证工具）
主要函数：main               遍历用例，逐个核对，打印结果
          check_expectation  参考解释器的结果和用例期望比较
          run_pl0            用 C++ 编译器运行一个用例
输入：tests/cases/**/meta.json 和源程序；命令行参数
输出：每个用例一行“一致 / 失败 / 差异·todo”，最后一行汇总；有失败时退出码为 1
作者：刘通良（C）    日期：2026-12-14
"""

import argparse
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent  # 仓库根目录
sys.path.insert(0, str(ROOT))  # 让下面能 import oracle.pl0ref

from oracle.pl0ref import run_source  # noqa: E402

CASES = ROOT / "tests" / "cases"

USAGE = """用参考解释器核对 tests/cases 的期望，并与 C++ 编译器做三方差分。

  python oracle/check_cases.py                        # 参考解释器 vs 用例期望（含 todo 用例）
  python oracle/check_cases.py --pl0 build/bin/pl0    # 再比对 pl0 run -O0 / -O1 / -O2
  python oracle/check_cases.py --pl0 ... -k fact      # 只看路径含 fact 的用例

判定：
  - 参考解释器必须与每个用例的期望一致（输出、编译错误 / 运行时错误、meta.json 列出的诊断编号）；
    不一致说明参考解释器或期望写错了，退出码 1。
  - 三方差分：同一输入下 pl0 各优化级别的退出状态和输出必须与参考解释器一致。
    active 用例不一致记为失败；todo 用例只列出来，不影响退出码。
"""


def normalize(text):
    """把输出文本切成行：统一换行符，去掉首尾空行和每行末尾的空格。全是空白时返回空列表。"""
    if not text.strip():
        return []
    lines = []
    for line in text.replace("\r\n", "\n").strip("\n").split("\n"):
        lines.append(line.rstrip())
    return lines


def supported(args):
    """返回 (参考解释器能不能运行这个用例, 要不要打开注释扩展)。"""
    comments = False
    for a in args:
        if a.startswith("--ext="):
            exts = set(a.split("=", 1)[1].split(","))
            if exts - {"comment"}:  # 有注释以外的扩展，参考解释器不支持
                return False, False
            comments = True
        elif a.startswith("--compat"):
            return False, False
    return True, comments


def output_strings(result):
    """把输出的整数变成字符串列表，方便和期望比较。"""
    strings = []
    for v in result.output:
        strings.append(str(v))
    return strings


def check_expectation(meta, run, result):
    """
    函数：check_expectation
    功能：参考解释器的结果和用例期望比较
    输入：meta 用例的 meta.json；run 其中一组输入和期望输出；result 参考解释器的结果
    输出：问题列表，一致时为空
    实现思想：按 expect 分三种：run 要正常结束且输出相同；compile-error 要编译不通过；
              runtime-error 要编译通过、运行出错。meta.json 里列出的诊断编号都要报出来
    """
    expect = meta.get("expect", "run")
    problems = []
    if expect == "run":
        if result.exit_code != 0:
            errors = []
            for d in result.diags:
                if d.severity == "error":
                    errors.append(str(d))
            text = f"期望正常运行，参考解释器失败：{errors}"
            if result.fault is not None:
                text += " " + str(result.fault)
            problems.append(text)
        elif output_strings(result) != normalize(run.get("output", "")):
            problems.append(f"输出不符：期望 {normalize(run.get('output', ''))}，参考解释器 {result.output}")
    elif expect == "compile-error":
        if result.compiled:
            problems.append("期望编译错误，参考解释器编译通过")
    elif expect == "runtime-error":
        if not result.compiled or result.fault is None:
            problems.append("期望运行时错误，参考解释器没有发生")
    for code in meta.get("diags", []):
        if code not in result.codes:
            problems.append(f"参考解释器没有报 E{code}")
    return problems


def run_pl0(pl0, source, args, level, stdin, timeout):
    """用 C++ 编译器运行一个用例，返回 (退出码, 输出的行, 标准错误)。"""
    command = [pl0, "run", str(source)] + args + [level]
    p = subprocess.run(command, input=stdin, capture_output=True,
                       text=True, encoding="utf-8", errors="replace", timeout=timeout)
    return p.returncode, normalize(p.stdout), p.stderr.strip()


def main():
    """
    函数：main
    功能：遍历 tests/cases 下的全部用例，逐个核对
    输出：退出码：参考解释器和期望不一致、或 active 用例三方差分不一致时为 1
    实现思想：对每个用例的每组输入，先用参考解释器运行并和期望比较；给了 --pl0 时，
              再用 C++ 编译器在每个优化级别下运行，退出状态和输出都要和参考解释器一样
    """
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=USAGE, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--pl0", help="pl0 可执行文件；给出时做三方差分")
    ap.add_argument("--levels", nargs="+", default=["-O0", "-O1", "-O2"])
    ap.add_argument("-k", dest="keyword", help="只看路径包含该子串的用例")
    ap.add_argument("--timeout", type=float, default=20.0)
    opts = ap.parse_args()

    expect_fail = 0  # 参考解释器和期望不一致的用例数
    diff_fail = 0    # active 用例三方差分不一致的个数
    diff_todo = 0    # todo 用例三方差分不一致的个数
    checked = 0
    skipped = 0
    for meta_path in sorted(CASES.rglob("meta.json")):
        rel = meta_path.parent.relative_to(CASES).as_posix()  # 用例目录，如 opt/licm_basic
        if opts.keyword and opts.keyword not in rel:
            continue
        meta = json.loads(meta_path.read_text(encoding="utf-8"))
        source_name = meta.get("source", "prog.pl0")
        if meta.get("lang") == "cminus" or source_name.endswith(".cm"):
            skipped += 1
            print(f"[跳过] {rel}：参考解释器只实现 PL/0")
            continue
        args = meta.get("args", [])
        ok, comments = supported(args)
        if not ok:
            skipped += 1
            print(f"[跳过] {rel}：参考解释器只实现严格模式（args={args}）")
            continue
        source_path = meta_path.parent / source_name
        source = source_path.read_text(encoding="utf-8")
        todo = meta.get("status") == "todo"
        problems = []
        differences = []
        runs = meta.get("runs") or [{"input": "", "output": ""}]  # 没写 runs 就是一组空输入
        for i in range(len(runs)):
            run = runs[i]
            tag = ""
            if len(meta.get("runs") or []) > 1:
                tag = f"第 {i + 1} 组输入："
            result = run_source(source, run.get("input", ""), comments=comments)
            for p in check_expectation(meta, run, result):
                problems.append(tag + p)
            if not opts.pl0:
                continue
            # 三方差分：退出状态要一样；都正常结束时输出也要一样
            want_ok = result.exit_code == 0
            want_out = output_strings(result)
            for level in opts.levels:
                try:
                    code, out, err = run_pl0(opts.pl0, source_path, args, level, run.get("input", ""),
                                             opts.timeout)
                except subprocess.TimeoutExpired:
                    differences.append(f"{tag}pl0 {level} 超时")
                    continue
                got_ok = code == 0
                if got_ok != want_ok or (got_ok and out != want_out):
                    text = (f"{tag}pl0 {level} 退出码 {code}、输出 {out}，参考解释器退出码 "
                            f"{result.exit_code}、输出 {result.output}")
                    if err and code != 0:
                        text += "；pl0 stderr：" + err[:160]
                    differences.append(text)
        checked += 1
        if problems:
            expect_fail += 1
        if differences:
            if todo:
                diff_todo += 1
            else:
                diff_fail += 1
        if problems or (differences and not todo):
            mark = "失败"
        elif differences:
            mark = "差异·todo"
        else:
            mark = "一致"
        print(f"[{mark}] {rel}")
        for p in problems + differences:
            print(f"      {p}")

    summary = f"\n核对 {checked} 个用例（跳过 {skipped} 个）：参考解释器与期望不一致 {expect_fail} 个"
    if opts.pl0:
        summary += f"；三方差分不一致：active {diff_fail} 个，todo {diff_todo} 个"
    print(summary)
    if expect_fail or diff_fail:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
