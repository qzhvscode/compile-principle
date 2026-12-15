#!/usr/bin/env python3
"""用例驱动器：编译并运行 tests/cases/**/meta.json 描述的每个用例。

每个用例是一个目录，至少包含：
  prog.pl0     源程序
  meta.json    用例描述（字段见 tests/cases/README.md）

用法：
  python tests/run_cases.py --pl0 build/bin/pl0            # 跑全部 active 用例
  python tests/run_cases.py --pl0 ... --compliance-only    # 只跑合规红线
  python tests/run_cases.py --pl0 ... --include-todo       # 连 todo 用例也跑（看进度）
  python tests/run_cases.py --coverage                     # 打印 C01–C25 的用例覆盖情况
  python tests/run_cases.py --pl0 ... -k fact              # 只跑路径含 fact 的用例

退出码：有 active 用例失败为 1，否则为 0（todo 用例不影响退出码）。
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CASES = ROOT / "cases"
COMPLIANCE_IDS = [f"C{i:02d}" for i in range(1, 26)]
VALID_STATUS = {"active", "todo"}
VALID_EXPECT = {"run", "compile-error", "runtime-error"}
VALID_LANG = {"pl0", "cminus"}


def load_cases(keyword: str | None):
    for meta_path in sorted(CASES.rglob("meta.json")):
        case_dir = meta_path.parent
        rel = case_dir.relative_to(CASES).as_posix()
        if keyword and keyword not in rel:
            continue
        try:
            meta = json.loads(meta_path.read_text(encoding="utf-8"))
        except json.JSONDecodeError as e:
            yield rel, case_dir, None, f"meta.json 不是合法 JSON：{e}"
            continue
        problem = validate(meta, case_dir)
        yield rel, case_dir, meta, problem


def validate(meta: dict, case_dir: Path) -> str | None:
    if meta.get("status") not in VALID_STATUS:
        return f"status 必须是 {sorted(VALID_STATUS)} 之一"
    if meta.get("expect", "run") not in VALID_EXPECT:
        return f"expect 必须是 {sorted(VALID_EXPECT)} 之一"
    if meta.get("lang", "pl0") not in VALID_LANG:
        return f"lang 必须是 {sorted(VALID_LANG)} 之一"
    if not (case_dir / meta.get("source", "prog.pl0")).is_file():
        return f"找不到源程序 {meta.get('source', 'prog.pl0')}"
    for c in meta.get("compliance", []):
        if c not in COMPLIANCE_IDS:
            return f"未知合规编号 {c}"
    return None


def normalize(text: str) -> list[str]:
    return [line.rstrip() for line in text.replace("\r\n", "\n").strip("\n").split("\n")] if text.strip() else []


def run_one(pl0: str, case_dir: Path, meta: dict, timeout: float) -> list[str]:
    """返回失败原因列表；空列表表示通过。"""
    src = str(case_dir / meta.get("source", "prog.pl0"))
    extra = list(meta.get("args", []))
    if meta.get("lang") == "cminus" and not src.endswith(".cm") and not any(a.startswith("--lang=") for a in extra):
        extra.append("--lang=cminus")
    args = [pl0, "run", src, *extra]
    expect = meta.get("expect", "run")
    runs = meta.get("runs") or [{"input": "", "output": ""}]
    errors: list[str] = []
    for i, r in enumerate(runs):
        tag = f"第 {i + 1} 组输入" if len(runs) > 1 else ""
        try:
            p = subprocess.run(args, input=r.get("input", ""), capture_output=True, text=True,
                               encoding="utf-8", errors="replace", timeout=timeout)
        except subprocess.TimeoutExpired:
            errors.append(f"{tag} 超时（>{timeout}s）")
            continue
        if expect == "run":
            if p.returncode != 0:
                errors.append(f"{tag} 退出码 {p.returncode}，stderr：{p.stderr.strip()[:300]}")
            elif normalize(p.stdout) != normalize(r.get("output", "")):
                errors.append(f"{tag} 输出不符\n      期望：{normalize(r.get('output', ''))}\n      实际：{normalize(p.stdout)}")
        else:
            if p.returncode == 0:
                errors.append(f"{tag} 期望{'编译' if expect == 'compile-error' else '运行时'}错误，但程序正常结束")
            for code in meta.get("diags", []):
                if f"E{code}" not in p.stderr and f"E{code}" not in p.stdout:
                    errors.append(f"{tag} 输出中没有错误编号 E{code}")
    return errors


def print_coverage(all_cases) -> None:
    table = {c: {"active": [], "todo": []} for c in COMPLIANCE_IDS}
    for rel, _, meta, problem in all_cases:
        if meta is None or problem:
            continue
        for c in meta.get("compliance", []):
            table[c][meta["status"]].append(rel)
    print("合规条目  active  todo  用例")
    for c in COMPLIANCE_IDS:
        a, t = table[c]["active"], table[c]["todo"]
        mark = "✔" if a else ("…" if t else "✘")
        print(f"{mark} {c}     {len(a):>4}  {len(t):>4}  {', '.join(a + t)[:90]}")
    missing = [c for c in COMPLIANCE_IDS if not table[c]["active"] and not table[c]["todo"]]
    print(f"\n尚无任何用例的条目：{', '.join(missing) if missing else '无'}")
    print("说明：C22–C25 属于报告、分工、上交物，证据主要在 docs/，可以没有程序用例。")


def main() -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
        sys.stderr.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--pl0", help="pl0 可执行文件路径")
    ap.add_argument("--compliance-only", action="store_true", help="只跑带合规编号的用例")
    ap.add_argument("--include-todo", action="store_true", help="同时运行 todo 用例（只报告，不影响退出码）")
    ap.add_argument("--coverage", action="store_true", help="打印合规覆盖表后退出")
    ap.add_argument("-k", dest="keyword", help="只跑路径包含该子串的用例")
    ap.add_argument("--timeout", type=float, default=10.0)
    ns = ap.parse_args()

    all_cases = list(load_cases(ns.keyword))
    if ns.coverage:
        print_coverage(all_cases)
        return 0
    if not ns.pl0:
        ap.error("需要 --pl0")

    passed = failed = skipped = todo_pass = 0
    for rel, case_dir, meta, problem in all_cases:
        if problem:
            print(f"[格式错误] {rel}: {problem}")
            failed += 1
            continue
        if ns.compliance_only and not meta.get("compliance"):
            continue
        is_todo = meta["status"] == "todo"
        if is_todo and not ns.include_todo:
            skipped += 1
            print(f"[待实现] {rel}  （{meta.get('milestone', '?')}，负责人 {meta.get('owner', '?')}）")
            continue
        errors = run_one(ns.pl0, case_dir, meta, ns.timeout)
        if not errors:
            if is_todo:
                todo_pass += 1
                print(f"[已可通过] {rel}  ← 可以把 status 改成 active 了")
            else:
                passed += 1
                print(f"[通过] {rel}")
        elif is_todo:
            skipped += 1
            print(f"[待实现] {rel}: {errors[0].splitlines()[0]}")
        else:
            failed += 1
            print(f"[失败] {rel}")
            for e in errors:
                print(f"    {e}")

    print(f"\n通过 {passed}，失败 {failed}，待实现 {skipped}" + (f"，todo 中已可通过 {todo_pass}" if todo_pass else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
