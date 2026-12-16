#!/usr/bin/env python3
"""校验报告第 16 章附录中的「主要函数说明表」与「16.3 关键代码片段」与源码真实一致。

用法：
    python3 tools/report/check_functions.py [--appendix docs/report/B/16-appendix.md]

行为：
  1. 强制将 stdout/stderr 设为 UTF-8（防 Windows cp1252 重定向编码崩溃）；
  2. 解析指定 Markdown 文件中表头包含「函数名」与「所属文件」的表格，逐一核对源码文件存在及真实函数/方法定义；
  3. 若文件包含 `## 16.3` 关键代码片段小节，逐段提取每个代码块及其标注源文件路径，逐行核对代码内容
     在对应源文件中作为连续子序列原样存在（允许显式 `……（下略）` 节选标记按段匹配，禁止擅自删改源码与注释）；
  4. 任意条目缺失、文件不存在或代码片段与源码逐行不匹配即返回退出码 1；全部通过返回退出码 0。
"""

from __future__ import annotations

import argparse
from pathlib import Path
import re
import sys


def ensure_utf8_stdio() -> None:
    """将标准输出与标准错误重配置为 UTF-8，避免 Windows cp1252 重定向崩溃。"""
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            try:
                stream.reconfigure(encoding="utf-8", errors="replace")
            except Exception:
                pass


def strip_c_like_comments(text: str) -> str:
    """移除 C/C++/JS 单行与块注释，保留换行以维持行号。"""
    pattern = re.compile(r"//[^\n]*|/\*[\s\S]*?\*/")
    return pattern.sub(lambda m: "\n" * m.group(0).count("\n"), text)


def strip_python_comments(text: str) -> str:
    """移除 Python 整行与行尾注释（保守处理，不破坏 def 头部）。"""
    out: list[str] = []
    for line in text.splitlines():
        idx = line.find("#")
        if idx >= 0 and not re.search(r"['\"].*#", line[: idx + 1]):
            out.append(line[:idx])
        else:
            out.append(line)
    return "\n".join(out)


def clean_cell(raw: str) -> str:
    """清理表格单元格首尾空白、加粗与反引号。"""
    s = raw.strip()
    s = re.sub(r"^\*\*|\*\*$", "", s).strip()
    s = s.strip("`").strip()
    return s


def normalize_func_name(raw: str) -> str:
    """从单元格提取规范函数名（去掉参数列表与返回修饰）。"""
    s = clean_cell(raw)
    if "(" in s:
        s = s.split("(", 1)[0].strip()
    return s


def has_definition(source_path: Path, func_name: str) -> bool:
    """判断 func_name 在 source_path 中是否存在真实函数或方法定义。"""
    raw = source_path.read_text(encoding="utf-8", errors="replace")
    suffix = source_path.suffix.lower()

    if suffix == ".py":
        cleaned = strip_python_comments(raw)
        short = func_name.split(".")[-1]
        pat = re.compile(rf"^\s*(?:async\s+)?def\s+{re.escape(short)}\s*\(", re.M)
        return pat.search(cleaned) is not None

    if suffix in (".js", ".mjs", ".ts"):
        cleaned = strip_c_like_comments(raw)
        short = func_name.split(".")[-1]
        pat_fn = re.compile(rf"\b(?:async\s+)?function\s+{re.escape(short)}\s*\(")
        pat_method = re.compile(rf"^\s*(?:async\s+)?{re.escape(short)}\s*\([^;]*\)\s*\{{", re.M)
        pat_const = re.compile(rf"\b(?:const|let|var)\s+{re.escape(short)}\s*=\s*(?:async\s*)?(?:function\b|\()")
        return any(p.search(cleaned) for p in (pat_fn, pat_method, pat_const))

    cleaned = strip_c_like_comments(raw)
    candidates = [func_name]
    if "::" in func_name:
        short = func_name.split("::")[-1]
        candidates.append(short)

    for idx, cand in enumerate(candidates):
        esc = re.escape(cand)
        def_pat = re.compile(
            rf"(?<![\w.>:\-])"
            rf"(?:[\w:<>,\*&]+\s+)*"
            rf"{esc}\s*\([^;{{}}]*\)\s*"
            rf"(?:(?:const|noexcept|override|final)\s*)*"
            rf"(?:->\s*[^;{{}}]+?\s*)?"
            rf"(?::\s*[^;{{}}]+?\s*)?"
            rf"\{{",
            re.S,
        )
        for m in def_pat.finditer(cleaned):
            prefix = cleaned[max(0, m.start() - 32) : m.start()]
            if re.search(r"\b(if|while|for|switch|catch|return)\s*$", prefix):
                continue
            if idx == 1:
                owner = func_name.split("::")[0]
                if not re.search(rf"\b(?:class|struct|namespace)\s+{re.escape(owner)}\b", cleaned):
                    continue
            return True
    return False


def parse_function_tables(md_text: str) -> list[tuple[int, str, str]]:
    """解析 Markdown 中所有表头含「函数名」和「所属文件」的表格行。"""
    entries: list[tuple[int, str, str]] = []
    lines = md_text.splitlines()
    i = 0
    while i < len(lines):
        line = lines[i].strip()
        if line.startswith("|") and line.endswith("|"):
            headers = [clean_cell(c) for c in line.strip("|").split("|")]
            if "函数名" in headers and "所属文件" in headers and i + 1 < len(lines):
                sep = lines[i + 1].strip()
                if sep.startswith("|") and "---" in sep:
                    fn_col = headers.index("函数名")
                    file_col = headers.index("所属文件")
                    j = i + 2
                    while j < len(lines):
                        row_line = lines[j].strip()
                        if not (row_line.startswith("|") and row_line.endswith("|")):
                            break
                        cols = [c.strip() for c in row_line.strip("|").split("|")]
                        if len(cols) > max(fn_col, file_col):
                            fn = normalize_func_name(cols[fn_col])
                            rel_file = clean_cell(cols[file_col])
                            if fn and rel_file:
                                entries.append((j + 1, fn, rel_file))
                        j += 1
                    i = j
                    continue
        i += 1
    return entries


def parse_code_snippets(md_text: str) -> list[tuple[int, str, list[str]]]:
    """解析 ## 16.3 节下所有带源码路径标注的围栏代码块。

    返回列表元素为 (代码块起始行号, 标注相对路径, 代码行列表)。
    """
    lines = md_text.splitlines()
    in_sec = False
    snippets: list[tuple[int, str, list[str]]] = []
    last_src_file: str | None = None

    i = 0
    while i < len(lines):
        s = lines[i].strip()
        if re.match(r"^##\s+16\.3\b", s):
            in_sec = True
            i += 1
            continue
        if in_sec and re.match(r"^##\s+", s) and not re.match(r"^###", s):
            break
        if not in_sec:
            i += 1
            continue

        # 提取列表标题行中的源码文件路径，如：1. **`src/lex/lexer.cpp` — `Lexer::next`**
        m_path = re.search(r"`([A-Za-z0-9_./-]+\.(?:cpp|hpp|c|h|py|js|mjs|ts))`", s)
        if m_path and not s.startswith("```"):
            last_src_file = m_path.group(1)

        if s.startswith("```"):
            start_lineno = i + 1
            code_lines: list[str] = []
            j = i + 1
            while j < len(lines) and not lines[j].strip().startswith("```"):
                code_lines.append(lines[j].rstrip("\r"))
                j += 1
            if last_src_file:
                snippets.append((start_lineno, last_src_file, code_lines))
            else:
                snippets.append((start_lineno, "", code_lines))
            i = j + 1
            continue
        i += 1
    return snippets


def find_subsequence(haystack: list[str], needle: list[str], start_at: int = 0) -> int:
    """在 haystack[start_at:] 中查找连续子序列 needle，命中返回起始下标，否则返回 -1。"""
    if not needle:
        return start_at
    limit = len(haystack) - len(needle) + 1
    first = needle[0]
    for pos in range(start_at, limit):
        if haystack[pos] == first and haystack[pos : pos + len(needle)] == needle:
            return pos
    return -1


def verify_code_snippets(repo_root: Path, md_text: str) -> tuple[int, list[str]]:
    """逐行校验 16.3 关键代码片段与源码完全一致。"""
    snippets = parse_code_snippets(md_text)
    failures: list[str] = []
    for lineno, rel_file, code_lines in snippets:
        if not rel_file:
            failures.append(f"第 {lineno} 行代码块缺少源码文件路径标注")
            continue
        src_path = (repo_root / rel_file).resolve()
        try:
            src_path.relative_to(repo_root)
        except ValueError:
            failures.append(f"第 {lineno} 行代码块路径越出仓库根目录 -> {rel_file}")
            continue
        if not src_path.is_file():
            failures.append(f"第 {lineno} 行代码块源文件不存在 -> {rel_file}")
            continue

        src_lines = [ln.rstrip("\r") for ln in src_path.read_text(encoding="utf-8").splitlines()]
        # 支持显式省略行 `……（下略）` 分段校验，无省略行则要求整段连续逐行匹配
        chunks: list[list[str]] = []
        cur: list[str] = []
        for ln in code_lines:
            if "……（下略）" in ln or "... (omitted)" in ln:
                if cur:
                    chunks.append(cur)
                    cur = []
            else:
                cur.append(ln)
        if cur:
            chunks.append(cur)

        cursor = 0
        for c_idx, chunk in enumerate(chunks):
            pos = find_subsequence(src_lines, chunk, cursor)
            if pos < 0:
                # 定位首个不匹配行，给出精确排错提示
                first_missing = next((ln for ln in chunk if ln not in src_lines), chunk[0] if chunk else "")
                failures.append(
                    f"第 {lineno} 行代码块（{rel_file} 第 {c_idx + 1} 段）与源码逐行不匹配，"
                    f"示例异常行：{first_missing.strip()!r}"
                )
                break
            cursor = pos + len(chunk)
    return len(snippets), failures


def main(argv: list[str] | None = None) -> int:
    ensure_utf8_stdio()
    parser = argparse.ArgumentParser(description="核验第 16 章主要函数说明表与关键代码片段源码一致性")
    parser.add_argument(
        "--appendix",
        default="docs/report/B/16-appendix.md",
        help="第 16 章附录 Markdown 路径（默认：docs/report/B/16-appendix.md）",
    )
    args = parser.parse_args(argv)

    repo_root = Path(__file__).resolve().parents[2]
    appendix_path = Path(args.appendix)
    if not appendix_path.is_absolute():
        appendix_path = (repo_root / appendix_path).resolve()

    if not appendix_path.is_file():
        print(f"[失败] 找不到附录文件：{appendix_path}", file=sys.stderr)
        return 1

    md_text = appendix_path.read_text(encoding="utf-8")
    entries = parse_function_tables(md_text)
    if not entries:
        print(f"[失败] 未在 {appendix_path} 中解析到含「函数名」「所属文件」列的函数说明表", file=sys.stderr)
        return 1

    failures: list[str] = []
    for lineno, func_name, rel_file in entries:
        src_path = (repo_root / rel_file).resolve()
        try:
            src_path.relative_to(repo_root)
        except ValueError:
            failures.append(f"第 {lineno} 行：路径越出仓库根目录 -> {rel_file}")
            continue
        if not src_path.is_file():
            failures.append(f"第 {lineno} 行：源码文件不存在 -> {rel_file}（函数 {func_name}）")
            continue
        if not has_definition(src_path, func_name):
            failures.append(f"第 {lineno} 行：未在 {rel_file} 中找到函数定义 -> {func_name}")

    snippet_count, snippet_failures = verify_code_snippets(repo_root, md_text)
    failures.extend(snippet_failures)

    if failures:
        print(
            f"[失败] 共校验 {len(entries)} 个函数与 {snippet_count} 段代码，发现 {len(failures)} 处问题：",
            file=sys.stderr,
        )
        for item in failures:
            print(f"  - {item}", file=sys.stderr)
        return 1

    print(
        f"[通过] 已校验 {len(entries)} 个核心函数定义与 {snippet_count} 段关键代码片段，全部与源码逐行一致。"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
