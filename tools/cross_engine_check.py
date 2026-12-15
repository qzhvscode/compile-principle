#!/usr/bin/env python3
"""对拍所有 PL/0 用例的四引擎 CLI 输出。"""
import argparse
import json
import subprocess
from pathlib import Path


CASES = Path(__file__).resolve().parents[1] / "tests" / "cases"
ENGINES = ("rd", "ll1", "slr", "opg")
VIEWS = ("events", "quad", "backpatch", "symtab", "xref")
PROVENANCE_KEYS = {"prov", "provenance", "prov_id"}


def without_provenance(value):
    if isinstance(value, dict):
        return {key: without_provenance(item) for key, item in value.items()
                if key not in PROVENANCE_KEYS}
    if isinstance(value, list):
        return [without_provenance(item) for item in value]
    return value


def first_frontend_error(diagnostics):
    for diag in diagnostics:
        if diag["severity"] in ("error", "fatal") and 1000 <= diag["code"] < 3000:
            begin = diag["range"]["begin"]
            return (diag["code"], begin["line"], begin["col"], begin["offset"])
    return None


def run_dump(pl0, source, engine):
    result = subprocess.run(
        [str(pl0), "dump", str(source), "--parser=" + engine,
         "--what=" + ",".join(VIEWS), "--json"],
        capture_output=True, text=True, encoding="utf-8", timeout=30, check=False,
    )
    try:
        data = json.loads(result.stdout)
        diagnostics = json.loads(result.stderr)["diagnostics"] if result.stderr.strip() else []
        expected_status = int(any(d["severity"] in ("error", "fatal") for d in diagnostics))
        if result.returncode != expected_status:
            raise ValueError(f"退出码 {result.returncode}，诊断对应的预期退出码 {expected_status}")
        return ([without_provenance(data[view]) for view in VIEWS], diagnostics)
    except (KeyError, TypeError, ValueError) as error:
        raise ValueError(f"{engine} 的 dump 结果无效，退出码 {result.returncode}，"
                         f"stderr {result.stderr.strip()!r}") from error


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pl0", type=Path, required=True)
    args = parser.parse_args()
    pl0 = args.pl0.resolve()
    if not pl0.is_file():
        parser.error(f"找不到可执行文件 {pl0}")
    programs = sorted(CASES.rglob("*.pl0"))
    if not programs:
        parser.error(f"{CASES} 中没有 PL/0 程序")

    views_match = first_match = failed = different_diagnostics = 0
    for source in programs:
        label = source.relative_to(CASES).as_posix()
        try:
            results = [run_dump(pl0, source, engine) for engine in ENGINES]
            first_errors = [first_frontend_error(diags) for _, diags in results]
        except (OSError, TypeError, ValueError, KeyError, subprocess.TimeoutExpired) as error:
            failed += 1
            print(f"[失败] {label}：{error}")
            continue

        if any(diags != results[0][1] for _, diags in results[1:]):
            different_diagnostics += 1

        if any(site is not None for site in first_errors):
            if all(site == first_errors[0] for site in first_errors[1:]):
                first_match += 1
            else:
                failed += 1
                details = ", ".join(f"{name}={site}" for name, site in zip(ENGINES, first_errors))
                print(f"[失败] {label}：首错编号与位置不一致，{details}")
        else:
            baseline = results[0][0]
            differences = []
            for engine, (views, _) in zip(ENGINES[1:], results[1:]):
                changed = [name for name, left, right in zip(VIEWS, baseline, views) if left != right]
                if changed:
                    differences.append(engine + "=" + ",".join(changed))
            if differences:
                failed += 1
                print(f"[失败] {label}：与 rd 不同的视图，" + ", ".join(differences))
            else:
                views_match += 1

    print(f"扫描 {len(programs)} 个程序，五视图全一致 {views_match} 个，"
          f"前端错误首错一致 {first_match} 个，不一致 {failed} 个。")
    print(f"完整诊断列表有差异 {different_diagnostics} 个。")
    return int(failed != 0)


if __name__ == "__main__":
    raise SystemExit(main())
