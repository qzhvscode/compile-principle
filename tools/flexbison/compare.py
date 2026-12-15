#!/usr/bin/env python3
"""Flex/Bison 对照前端验收：词法流一致、接受/拒绝与 RD 一致、首错行号一致率与吞吐量。"""
from __future__ import annotations

import argparse
import json
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CASES = ROOT / "tests" / "cases"
TOKEN_LINE = re.compile(r"^(\d+):(\d+)\t(\S+)\t(.*)$")


def run(command: list[str], timeout: float = 60.0) -> subprocess.CompletedProcess:
    return subprocess.run(command, capture_output=True, text=True, encoding="utf-8",
                          errors="replace", timeout=timeout)


def line_offsets(source: bytes) -> list[int]:
    offsets = [0]
    i = 0
    while i < len(source):
        if source[i] == 0x0D and i + 1 < len(source) and source[i + 1] == 0x0A:
            i += 2
            offsets.append(i)
        elif source[i] in (0x0A, 0x0D):
            i += 1
            offsets.append(i)
        else:
            i += 1
    return offsets


def cpp_token_tuple(token: dict) -> tuple:
    name = token["name"]
    value = token["value"] if name == "INTEGER" else 0
    begin = token["range"]["begin"]
    return (name, token["lexeme"], begin["line"], begin["col"], begin["offset"], value)


def flex_token_tuple(token: dict) -> tuple:
    value = token["value"] if token["name"] == "INTEGER" else 0
    return (token["name"], token["lexeme"], token["line"], token["col"], token["offset"], value)


def tokens_from_dump(path: Path, pl0: Path) -> tuple[list[tuple], list[dict], bool, int]:
    result = run([str(pl0), "dump", str(path), "--parser=rd", "--what=tokens", "--json"])
    try:
        data = json.loads(result.stdout) if result.stdout.strip() else {}
    except json.JSONDecodeError:
        data = {}
    try:
        diagnostics = json.loads(result.stderr)["diagnostics"] if result.stderr.strip() else []
    except (json.JSONDecodeError, KeyError, TypeError):
        diagnostics = []
    frontend = [d for d in diagnostics
                if d.get("severity") in ("error", "fatal") and 1000 <= d.get("code", 0) < 3000]
    accepted = not frontend
    first_line = frontend[0]["range"]["begin"]["line"] if frontend else 0
    tokens = [cpp_token_tuple(t) for t in data.get("tokens", [])]
    if not tokens or tokens[-1][0] != "EOF":
        # 语法错误时 RD 可能提前停止；用完整 DFA 扫描还原全量词法流。
        scanned = run([str(pl0), "dfa", "--scan", str(path)])
        source = path.read_bytes()
        offsets = line_offsets(source)
        tokens = []
        for line in scanned.stdout.splitlines():
            match = TOKEN_LINE.match(line)
            if not match:
                continue
            line_no, col, name, lexeme = int(match.group(1)), int(match.group(2)), match.group(3), match.group(4)
            offset = offsets[line_no - 1] + col - 1 if line_no - 1 < len(offsets) else 0
            value = 0
            if name == "INTEGER":
                try:
                    value = int(lexeme) if lexeme and int(lexeme) <= 2147483647 else 0
                except ValueError:
                    value = 0
            tokens.append((name, lexeme, line_no, col, offset, value))
    return tokens, diagnostics, accepted, first_line


def line_count(paths: list[Path]) -> int:
    return sum(len(p.read_text(encoding="utf-8").splitlines()) for p in paths)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pl0", type=Path, required=True)
    parser.add_argument("--flexbison", type=Path, required=True)
    args = parser.parse_args()
    pl0 = args.pl0.resolve()
    flexbison = args.flexbison.resolve()
    if not pl0.is_file() or not flexbison.is_file():
        parser.error("找不到 --pl0 或 --flexbison 可执行文件")

    temp_dir = Path(tempfile.mkdtemp(prefix="pl0-flexbison-"))
    try:
        generated = run([str(pl0), "fuzz", "gen", "--count=2000", "--seed=1", f"--out={temp_dir}"])
        if generated.returncode != 0:
            print("[失败] pl0 fuzz gen 失败：", generated.stderr.strip(), file=sys.stderr)
            return 1
        programs = sorted(CASES.rglob("*.pl0")) + sorted(temp_dir.glob("*.pl0"))
        print(f"程序数：{len(programs)}（tests/cases {len(sorted(CASES.rglob('*.pl0')))} + fuzz 2000）")

        total_bytes = 0
        token_mismatch = 0
        accept_mismatch = 0
        rejected = 0
        line_matches = 0
        cpp_seconds = 0.0
        flex_seconds = 0.0
        for index, program in enumerate(programs):
            source = program.read_bytes()
            total_bytes += len(source)
            start = time.perf_counter()
            cpp_tokens, _diagnostics, cpp_accept, cpp_line = tokens_from_dump(program, pl0)
            cpp_seconds += time.perf_counter() - start

            start = time.perf_counter()
            tokens_result = run([str(flexbison), "--tokens", str(program)])
            try:
                flex_tokens = [flex_token_tuple(t) for t in json.loads(tokens_result.stdout)]
            except json.JSONDecodeError:
                flex_tokens = []
            flex_seconds += time.perf_counter() - start
            parse_result = run([str(flexbison), "--parse", str(program)])
            try:
                parsed = json.loads(parse_result.stdout)
            except json.JSONDecodeError:
                parsed = {"accept": False, "line": 0}

            if cpp_tokens != flex_tokens:
                if token_mismatch < 5:
                    first = next((i for i, (a, b) in enumerate(zip(cpp_tokens, flex_tokens)) if a != b), None)
                    print(f"[词法不一致] {program.relative_to(ROOT) if program.is_relative_to(ROOT) else program.name}: "
                          f"cpp={len(cpp_tokens)} flex={len(flex_tokens)} first_diff={first}")
                    if first is not None and first < min(len(cpp_tokens), len(flex_tokens)):
                        print(f"  cpp : {cpp_tokens[first]}")
                        print(f"  flex: {flex_tokens[first]}")
                token_mismatch += 1
            if cpp_accept != bool(parsed.get("accept", False)):
                if accept_mismatch < 10:
                    print(f"[判定不一致] {program.name}: cpp={cpp_accept} flex={parsed}")
                accept_mismatch += 1
            if not cpp_accept:
                rejected += 1
                if int(parsed.get("line", 0)) == int(cpp_line):
                    line_matches += 1

        megabytes = total_bytes / (1024.0 * 1024.0)
        cpp_mbps = megabytes / cpp_seconds if cpp_seconds > 0 else 0.0
        flex_mbps = megabytes / flex_seconds if flex_seconds > 0 else 0.0
        rate = (100.0 * line_matches / rejected) if rejected else 100.0
        cpp_lines = line_count([ROOT / "src" / "lex" / "lexer.cpp", ROOT / "src" / "parse" / "recursive_descent.cpp"])
        flex_lines = line_count([ROOT / "tools" / "flexbison" / "pl0.l", ROOT / "tools" / "flexbison" / "pl0.y",
                                 ROOT / "tools" / "flexbison" / "main.c"])
        print(f"词法流逐项一致：{len(programs) - token_mismatch}/{len(programs)}（不一致 {token_mismatch}）")
        print(f"接受/拒绝与 RD 一致：{len(programs) - accept_mismatch}/{len(programs)}（不一致 {accept_mismatch}）")
        print(f"拒绝用例首错行号一致率：{line_matches}/{rejected} = {rate:.2f}%")
        print(f"吞吐量：Flex/Bison 词法 {flex_mbps:.3f} MB/s；C++ dump(RD+token) {cpp_mbps:.3f} MB/s")
        print(f"代码行数对比：手写 C++（lexer.cpp + recursive_descent.cpp）{cpp_lines} 行；"
              f"Flex/Bison（pl0.l + pl0.y + main.c）{flex_lines} 行")
        if token_mismatch or accept_mismatch:
            print("FAIL flexbison.compare", file=sys.stderr)
            return 1
        print("PASS flexbison.compare")
        return 0
    finally:
        shutil.rmtree(temp_dir, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
