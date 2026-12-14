"""词法分析：按 docs/language-spec.md §1 的严格模式逐字符扫描，最长匹配。

与 C++ 词法器独立实现，只用于给出标准答案。
"""
from __future__ import annotations

from dataclasses import dataclass

from .diagnostics import DiagList

KEYWORDS = {
    "program", "const", "var", "procedure", "begin", "end", "if", "then", "else",
    "while", "do", "call", "read", "write", "odd",
}
INT32_MAX = 2**31 - 1

# 种别：ident、number、keyword（值即关键字本身）、op（值即运算符/界符本身）、eof
@dataclass(frozen=True)
class Token:
    kind: str
    text: str
    line: int
    col: int
    value: int = 0


def tokenize(source: str, diags: DiagList, comments: bool = False) -> list[Token]:
    tokens: list[Token] = []
    i, line, col = 0, 1, 1
    n = len(source)

    def advance(k: int = 1) -> None:
        nonlocal i, line, col
        for _ in range(k):
            if source[i] == "\n":
                line += 1
                col = 1
            else:
                col += 1
            i += 1

    while i < n:
        c = source[i]
        if c in " \t\r\n":
            advance()
            continue
        start_line, start_col = line, col
        if comments and (c == "{" or source.startswith("(*", i) or source.startswith("//", i)):
            if c == "/":
                while i < n and source[i] != "\n":
                    advance()
                continue
            close = "}" if c == "{" else "*)"
            end = source.find(close, i + (1 if c == "{" else 2))
            if end < 0:
                diags.error(1004, start_line, start_col, "注释未闭合")
                break
            advance(end + len(close) - i)
            continue
        if c.isascii() and c.isalpha():
            j = i
            while j < n and source[j].isascii() and source[j].isalnum():
                j += 1
            text = source[i:j]
            tokens.append(Token("keyword" if text in KEYWORDS else "ident", text, start_line, start_col))
            advance(j - i)
            continue
        if c.isascii() and c.isdigit():
            j = i
            while j < n and source[j].isascii() and source[j].isdigit():
                j += 1
            text = source[i:j]
            value = int(text)
            if value > INT32_MAX:
                diags.error(1003, start_line, start_col, f"整数 {text} 超过 2147483647")
                value = 0
            tokens.append(Token("number", text, start_line, start_col, value))
            advance(j - i)
            continue
        two = source[i:i + 2]
        if two in (":=", "<=", ">=", "<>"):
            tokens.append(Token("op", two, start_line, start_col))
            advance(2)
            continue
        if c in "+-*/=<>(),;":
            tokens.append(Token("op", c, start_line, start_col))
            advance()
            continue
        if c == ":":
            diags.error(1002, start_line, start_col, "孤立的“:”，需要“:=”")
            advance()
            continue
        # 非法字符：连续的非法字符合并为一条诊断
        j = i
        while j < n and not _starts_valid(source, j, comments):
            j += 1
        diags.error(1001, start_line, start_col, f"非法字符“{source[i:j]}”")
        advance(j - i)
    tokens.append(Token("eof", "", line, col))
    return tokens


def _starts_valid(source: str, i: int, comments: bool) -> bool:
    c = source[i]
    if c in " \t\r\n:+-*/=<>(),;" or (c.isascii() and c.isalnum()):
        return True
    return comments and c == "{"
