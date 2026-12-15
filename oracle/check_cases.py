#!/usr/bin/env python3
"""用参考解释器核对 tests/cases 的期望，并与 C++ 编译器做三方差分。

  python oracle/check_cases.py                        # 参考解释器 vs 用例期望（含 todo 用例）
  python oracle/check_cases.py --pl0 build/bin/pl0    # 再比对 pl0 run -O0 / -O1 / -O2
  python oracle/check_cases.py --pl0 ... -k fact      # 只看路径含 fact 的用例

判定：
  - 参考解释器必须与每个用例的期望一致（输出、编译错误 / 运行时错误、meta.json 列出的诊断编号）；
    不一致说明参考解释器或期望写错了，退出码 1。
  - 三方差分：同一输入下 pl0 各优化级别的退出状态和输出必须与参考解释器一致。
    active 用例不一致记为失败；todo 用例只列出来，不影响退出码。
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

from oracle.pl0ref import run_source  # noqa: E402

CASES = ROOT / "tests" / "cases"


def normalize(text: str) -> list[str]:
    return [line.rstrip() for line in text.replace("\r\n", "\n").strip("\n").split("\n")] if text.strip() else []


def supported(args: list[str]) -> tuple[bool, bool]:
    """返回 (参考解释器能否运行该用例, 是否开启注释扩展)。"""
    comments = False
    for a in args:
        if a.startswith("--ext="):
            exts = set(a.split("=", 1)[1].split(","))
            if exts - {"comment"}:
                return False, False
            comments = True
        elif a.startswith("--compat"):
            return False, False
    return True, comments


def check_expectation(meta: dict, run: dict, result) -> list[str]:
    expect = meta.get("expect", "run")
    problems = []
    if expect == "run":
        if result.exit_code != 0:
            problems.append(f"期望正常运行，参考解释器失败：{[str(d) for d in result.diags if d.severity == 'error']}"
                            f"{' ' + str(result.fault) if result.fault else ''}")
        elif [str(v) for v in result.output] != normalize(run.get("output", "")):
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


def run_pl0(pl0: str, source: Path, args: list[str], level: str, stdin: str, timeout: float):
    p = subprocess.run([pl0, "run", str(source), *args, level], input=stdin, capture_output=True,
                       text=True, encoding="utf-8", errors="replace", timeout=timeout)
    return p.returncode, normalize(p.stdout), p.stderr.strip()


def main() -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--pl0", help="pl0 可执行文件；给出时做三方差分")
    ap.add_argument("--levels", nargs="+", default=["-O0", "-O1", "-O2"])
    ap.add_argument("-k", dest="keyword", help="只看路径包含该子串的用例")
    ap.add_argument("--timeout", type=float, default=20.0)
    opts = ap.parse_args()

    expect_fail = diff_fail = diff_todo = checked = skipped = 0
    for meta_path in sorted(CASES.rglob("meta.json")):
        rel = meta_path.parent.relative_to(CASES).as_posix()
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
        problems: list[str] = []
        differences: list[str] = []
        for i, run in enumerate(meta.get("runs") or [{"input": "", "output": ""}]):
            tag = f"第 {i + 1} 组输入：" if len(meta.get("runs") or []) > 1 else ""
            result = run_source(source, run.get("input", ""), comments=comments)
            problems += [tag + p for p in check_expectation(meta, run, result)]
            if not opts.pl0:
                continue
            want = (result.exit_code == 0, [str(v) for v in result.output] if result.exit_code == 0 else None)
            for level in opts.levels:
                try:
                    code, out, err = run_pl0(opts.pl0, source_path, args, level, run.get("input", ""),
                                             opts.timeout)
                except subprocess.TimeoutExpired:
                    differences.append(f"{tag}pl0 {level} 超时")
                    continue
                got = (code == 0, out if code == 0 else None)
                if got != want:
                    differences.append(f"{tag}pl0 {level} 退出码 {code}、输出 {out}，参考解释器退出码 "
                                       f"{result.exit_code}、输出 {result.output}"
                                       f"{'；pl0 stderr：' + err[:160] if err and code != 0 else ''}")
        checked += 1
        expect_fail += bool(problems)
        if differences:
            if todo:
                diff_todo += 1
            else:
                diff_fail += 1
        mark = "失败" if problems or (differences and not todo) else ("差异·todo" if differences else "一致")
        print(f"[{mark}] {rel}")
        for p in problems + differences:
            print(f"      {p}")

    print(f"\n核对 {checked} 个用例（跳过 {skipped} 个）：参考解释器与期望不一致 {expect_fail} 个"
          + (f"；三方差分不一致：active {diff_fail} 个，todo {diff_todo} 个" if opts.pl0 else ""))
    return 1 if expect_fail or diff_fail else 0


if __name__ == "__main__":
    sys.exit(main())
