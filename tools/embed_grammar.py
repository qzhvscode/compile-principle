#!/usr/bin/env python3
"""从严格文法生成可独立编译的 C++ 内嵌文法。"""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "grammar/pl0.grammar"
OUTPUT = ROOT / "src/grammar/pl0_grammar_text.inc"
DELIMITER = "PL0GRAMMAR"
MAX_BYTES = 8192


def main() -> None:
    text = SOURCE.read_text(encoding="utf-8")
    if f"){DELIMITER}\"" in text:
        raise ValueError("文法包含原始字符串的结束分隔符")
    literals = []
    segment = []
    size = 0
    for char in text:
        width = len(char.encode("utf-8"))
        if size + width > MAX_BYTES:
            literals.append(f'R"{DELIMITER}({"".join(segment)}){DELIMITER}"')
            segment.clear()
            size = 0
        segment.append(char)
        size += width
    literals.append(f'R"{DELIMITER}({"".join(segment)}){DELIMITER}"')
    OUTPUT.write_text(
        "// 由 tools/embed_grammar.py 生成。\n" + "\n".join(literals) + "\n",
        encoding="utf-8", newline="\n",
    )


if __name__ == "__main__":
    main()
