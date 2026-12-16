#!/usr/bin/env python3
"""校验报告第 16 章附录中的「主要函数说明表」与源码真实定义一致。

用法：
    python3 tools/report/check_functions.py [--appendix docs/report/B/16-appendix.md]

行为：
  1. 解析指定 Markdown 文件中表头包含「函数名」与「所属文件」的表格；
  2. 核对每个「所属文件」在仓库根目录中真实存在；
  3. 剥离注释后检查每个「函数名」在对应源码文件中确有真实函数/方法定义（支持 C++、Python、JavaScript）；
  4. 任意条目缺失或文件不存在即输出明细并返回退出码 1；全部通过返回退出码 0。
"""

from __future__ import annotations

import argparse
from pathlib import Path
import re
import sys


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

    # C / C++ 源文件或头文件
    cleaned = strip_c_like_comments(raw)
    # 1. 精确匹配带限定符的函数定义：Class::method(...) { 或 free_fn(...) {
    # 允许参数表跨多行，后跟可选 const / noexcept / override / trailing return / 构造初始化列表，然后以 '{' 开始函数体
    escaped = re.escape(func_name)
    # 若提供 A::B，同时允许源码写成 A::B(...) { 或在类/命名空间内写成 B(...) {
    candidates = [func_name]
    if "::" in func_name:
        short = func_name.split("::")[-1]
        candidates.append(short)

    for idx, cand in enumerate(candidates):
        esc = re.escape(cand)
        # 避免匹配到函数调用：要求前面不是 '.' / '->' / '=' / '(' / ',' / 关键字 return
        # 且函数名作为完整标识符出现，参数表闭合后跟函数体 '{'（允许 C++ 修饰符或成员初始化列表）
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
            # 排除控制流语句或纯调用上下文
            if re.search(r"\b(if|while|for|switch|catch|return)\s*$", prefix):
                continue
            # 对降级短名，确保源码里也出现了外层类名/命名空间名（防止撞名）
            if idx == 1:
                owner = func_name.split("::")[0]
                if not re.search(rf"\b(?:class|struct|namespace)\s+{re.escape(owner)}\b", cleaned):
                    continue
            return True
    return False


def parse_function_tables(md_text: str) -> list[tuple[int, str, str]]:
    """解析 Markdown 中所有表头含「函数名」和「所属文件」的表格行。

    返回列表元素为 (行号, 函数名, 所属文件)。
    """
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


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="核验第 16 章主要函数说明表与源码真实定义一致性")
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

    entries = parse_function_tables(appendix_path.read_text(encoding="utf-8"))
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

    if failures:
        print(f"[失败] 共校验 {len(entries)} 个函数，发现 {len(failures)} 处问题：", file=sys.stderr)
        for item in failures:
            print(f"  - {item}", file=sys.stderr)
        return 1

    print(f"[通过] 已校验 {len(entries)} 个核心函数定义，全部在对应源码文件中真实存在。")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
