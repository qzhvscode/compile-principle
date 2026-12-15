#!/usr/bin/env python3
"""从严格文法生成可独立编译的 C++ 内嵌文法。"""
import argparse
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "grammar/pl0.grammar"
OUTPUT = ROOT / "src/grammar/pl0_grammar_text.inc"
DELIMITER = "PL0GRAMMAR"
MAX_BYTES = 8192


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=SOURCE)
    parser.add_argument("--output", type=Path, default=OUTPUT)
    parser.add_argument("--delimiter", default=DELIMITER)
    args = parser.parse_args()
    delimiter = args.delimiter
    if not re.fullmatch(r"[a-zA-Z0-9_]{1,16}", delimiter):
        parser.error("分隔符须为 1–16 个 ASCII 字母、数字或下划线")
    text = args.source.read_text(encoding="utf-8")
    if f"){delimiter}\"" in text:
        raise ValueError("文法包含原始字符串的结束分隔符")
    literals = []
    segment = []
    size = 0
    for char in text:
        width = len(char.encode("utf-8"))
        if size + width > MAX_BYTES:
            literals.append(f'R"{delimiter}({"".join(segment)}){delimiter}"')
            segment.clear()
            size = 0
        segment.append(char)
        size += width
    literals.append(f'R"{delimiter}({"".join(segment)}){delimiter}"')
    args.output.write_text(
        "// 由 tools/embed_grammar.py 生成。\n" + "\n".join(literals) + "\n",
        encoding="utf-8", newline="\n",
    )


if __name__ == "__main__":
    main()
