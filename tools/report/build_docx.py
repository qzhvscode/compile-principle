#!/usr/bin/env python3
"""确定性 Word 课程设计总报告生成脚本（严格对齐课程设计最新 Word 模板）。

用法：
    python3 tools/report/build_docx.py --out <仓库外输出目录> [--cover cover.json] [--final] [--preview-pdf]

版式与结构特性：
  1. 严格复刻最新模板规格：A4 纵向（595.3 × 841.9 pt，上下 72pt、左右 90pt，页眉距 42.5pt、页脚距 49.6pt）；
     中文字体严格使用模板原名「楷体_GB2312」（禁用英文别名），西文 Times New Roman；
     封面 36pt 双行居中标题（不加粗、无副标题）+ 16pt 120pt 首行缩进 5 字段（不加粗、不重复印学号）+ 16pt 居中日期；
     目录页「目  录」（15pt 居中）+ 原生 Word 目录域；
  2. 正文严格按模板原词原序组织为 9 个一级标题（H1）+ 1 个末尾附录（H1），绝不修改 A/C/D 源文件：
       1) 课程设计分工说明
       2) PL/0语言的语法图描述
       3) 系统设计（含 3 个模板指定 H2：系统的总体结构 / 主要功能模块的设计 / 系统运行流程）
       4) 系统实现（含全组 11 个核心章节，D/13-test.md 内部 13.1–13.4 动态重编号为 13.4.1–13.4.4）
       5) 系统主要函数说明（主要功能、输入\输出、实现思想）（横向 A4 分节，52 函数）
       6) 系统代码（必须有注释）（8 段逐行校验源码）
       7) 课程设计心得
       8) 建议和意见
       9) 参考资料
      10) 附录：构建指南、用例清单与专题技术材料（含 8 份专题附录 A–H）
  3. 精细排版保障：段前分页（page_break_before）杜绝空白页；表格表头设 w:tblHeader 与首行同页防孤立表头；
     严格按 OOXML Schema 规范顺序插入 w:pPr/w:tblPr 子元素；代码块智能断行绝不拆词；
     SVG 经 Inkscape 渲染 300 dpi PNG（禁用 cairosvg），宽图与函数说明表自动切横向 A4；
  4. 确定性与质量门禁：固定文档元数据与 ZIP 时间戳，双跑 .docx SHA-256 逐字节一致；
     强制 stdout/stderr UTF-8 防 Windows cp1252 重定向崩溃；--final 拦截待填项/占位引导语/封面空白横线/待同步注记；
     --preview-pdf 限时 300s 经本机 Word COM 刷新目录并导出预览 PDF。
"""

from __future__ import annotations

import argparse
from datetime import datetime
import hashlib
import io
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
from urllib.parse import unquote
import xml.etree.ElementTree as ET
import zipfile

from docx import Document
from docx.enum.section import WD_ORIENT, WD_SECTION
from docx.enum.table import WD_ALIGN_VERTICAL, WD_TABLE_ALIGNMENT
from docx.enum.text import WD_ALIGN_PARAGRAPH, WD_LINE_SPACING
from docx.oxml import OxmlElement, parse_xml
from docx.oxml.ns import nsdecls, qn
from docx.shared import Mm, Pt, RGBColor
from markdown_it import MarkdownIt
from markdown_it.token import Token
from PIL import Image


# ============================================================================
# 标准流 UTF-8 防崩溃初始化
# ============================================================================

def ensure_utf8_stdio() -> None:
    """将 stdout/stderr 设为 UTF-8，避免在 Windows cp1252 重定向管道下崩溃。"""
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            try:
                stream.reconfigure(encoding="utf-8", errors="replace")
            except Exception:
                pass


# ============================================================================
# 全局版式与模板常量
# ============================================================================

FIXED_DT = datetime(2026, 12, 15, 0, 0, 0)
FIXED_ZIP_TIME = (2026, 12, 15, 0, 0, 0)

# 严格使用老师模板原字体名，防止 Windows Word 回退宋体
BODY_FONT_EAST_ASIA = "楷体_GB2312"
BODY_FONT_ASCII = "Times New Roman"
CODE_FONT_ASCII = "Consolas"
CODE_FONT_EAST_ASIA = "SimSun"

# 老师模板实测纸张与边距（A4 纵向 595.3 × 841.9 pt）
A4_W_PT = 595.3
A4_H_PT = 841.9
PORTRAIT_TOP_PT = 72.0
PORTRAIT_BOTTOM_PT = 72.0
PORTRAIT_LEFT_PT = 90.0
PORTRAIT_RIGHT_PT = 90.0
HEADER_DIST_PT = 42.5
FOOTER_DIST_PT = 49.6
PORTRAIT_CONTENT_W_MM = 145.0
PORTRAIT_MAX_IMG_H_MM = 190.0

# 横向 A4 分节页（宽图与「系统主要函数说明」表格）
LANDSCAPE_TOP_PT = 54.0
LANDSCAPE_BOTTOM_PT = 54.0
LANDSCAPE_LEFT_PT = 64.0
LANDSCAPE_RIGHT_PT = 64.0
LANDSCAPE_CONTENT_W_MM = 250.0
LANDSCAPE_MAX_IMG_H_MM = 138.0

# OOXML ECMA-376 子元素规范顺序
PPR_ORDER = [
    "pStyle", "keepNext", "keepLines", "pageBreakBefore", "framePr",
    "widowControl", "numPr", "suppressLineNumbers", "pBdr", "shd",
    "tabs", "suppressAutoHyphens", "kinsoku", "wordWrap", "overflowPunct",
    "topLinePunct", "autoSpaceDE", "autoSpaceDN", "bidi", "adjustRightInd",
    "snapToGrid", "spacing", "ind", "contextualSpacing", "mirrorIndents",
    "suppressOverlap", "jc", "textDirection", "textAlignment", "textboxTightWrap",
    "outlineLvl", "divId", "cnfStyle", "rPr", "sectPr", "pPrChange",
]

TBLPR_ORDER = [
    "tblStyle", "tblpPr", "tblOverlap", "bidiVisual", "tblStyleRowBandSize",
    "tblStyleColBandSize", "tblW", "jc", "tblCellSpacing", "tblInd",
    "tblBorders", "shd", "tblLayout", "tblCellMar", "tblLook",
    "tblCaption", "tblDescription", "tblPrChange",
]

TCPR_ORDER = [
    "cnfStyle", "tcW", "gridSpan", "hMerge", "vMerge", "tcBorders",
    "shd", "noWrap", "tcMar", "textDirection", "tcFitText", "vAlign",
    "hideMark", "headers", "cellIns", "cellDel", "cellMerge", "tcPrChange",
]

RPR_ORDER = [
    "rStyle", "rFonts", "b", "bCs", "i", "iCs", "caps", "smallCaps",
    "strike", "dstrike", "outline", "shadow", "emboss", "imprint",
    "noProof", "snapToGrid", "vanish", "webHidden", "color", "spacing",
    "w", "kern", "position", "sz", "szCs", "highlight", "u", "effect",
    "bdr", "shd", "fitText", "vertAlign", "rtl", "cs", "em", "lang",
    "eastAsianLayout", "specVanish", "oMath", "rPrChange",
]

LANDSCAPE_FIGURES = {
    "architecture.svg",
    "runtime_flow.svg",
    "fact_cfg.svg",
}

ELECTRONIC_ONLY_FIGURES = {
    "overview.svg",
    "fact_parse_tree.svg",
    "fact_ast.svg",
    "fact_annotated_tree.svg",
    "fact_attribute_graph.svg",
}

# 默认封面字段（严格逐字对齐模板 5 字段，空白项绝不猜测）
DEFAULT_COVER: dict[str, object] = {
    "class": "__________________________",
    "student_id": [
        "162430329（刘有康）",
        "162430311（钱梓恒）",
        "162430313（刘通良）",
        "162430310（金正扬）",
    ],
    "advisor": "__________________________",
    "location": "__________________________",
    "period": "__________________________",
    "date": "______ 年 ____ 月 ____ 日",
}

# 全部参与组装的源文件路径（用于 --final 闸门全量扫描）
ALL_SOURCE_FILES: list[str] = [
    "docs/report/B/01-task.md",
    "docs/report/B/02-language.md",
    "docs/report/B/03-design.md",
    "docs/report/A/04-lexer.md",
    "docs/report/A/05-parser.md",
    "docs/report/B/06-semantic.md",
    "docs/report/B/07-ir.md",
    "docs/report/C/08-opt.md",
    "docs/report/C/09-verify.md",
    "docs/report/D/10-codegen.md",
    "docs/report/D/11-vm.md",
    "docs/report/B/12-tools.md",
    "docs/report/B/13-test.md",
    "docs/report/D/13-test.md",
    "docs/report/B/14-survey.md",
    "docs/report/B/15-summary.md",
    "docs/report/B/16-appendix.md",
    "docs/report/A/06-cminus.md",
    "docs/report/A/07-formatter.md",
    "docs/report/A/08-lsp.md",
    "docs/report/A/09-incremental.md",
    "docs/report/D/targets.md",
    "docs/report/D/vm.md",
    "docs/report/D/debug.md",
    "docs/report/D/接口与联调.md",
]

# 报告内部文件 -> 纸面章节名称映射（对齐最新模板标题与第 4–14 章唯一编号）
INTERNAL_REPORT_LABELS: dict[str, str] = {
    "docs/report/B/01-task.md": "「课程设计分工说明」",
    "docs/report/B/02-language.md": "「PL/0语言的语法图描述」",
    "docs/report/B/03-design.md": "「系统设计」",
    "docs/report/A/04-lexer.md": "第 4 章",
    "docs/report/A/05-parser.md": "第 5 章",
    "docs/report/B/06-semantic.md": "第 6 章",
    "docs/report/B/07-ir.md": "第 7 章",
    "docs/report/C/08-opt.md": "第 8 章",
    "docs/report/C/09-verify.md": "第 9 章",
    "docs/report/D/10-codegen.md": "第 10 章",
    "docs/report/D/11-vm.md": "第 11 章",
    "docs/report/B/12-tools.md": "第 12 章",
    "docs/report/B/13-test.md": "第 13 章",
    "docs/report/D/13-test.md": "第 13 章 13.4 节",
    "docs/report/B/14-survey.md": "第 14 章",
    "docs/report/B/15-summary.md": "「课程设计心得」与「参考资料」",
    "docs/report/B/16-appendix.md": "「系统主要函数说明」与附录",
    "docs/report/A/06-cminus.md": "专题附录 A",
    "docs/report/A/07-formatter.md": "专题附录 B",
    "docs/report/A/08-lsp.md": "专题附录 C",
    "docs/report/A/09-incremental.md": "专题附录 D",
    "docs/report/D/targets.md": "专题附录 E",
    "docs/report/D/vm.md": "专题附录 F",
    "docs/report/D/debug.md": "专题附录 G",
    "docs/report/D/接口与联调.md": "专题附录 H",
}


# ============================================================================
# OOXML 规范顺序写入与字体/段落/表格底层工具
# ============================================================================

def insert_ooxml_ordered(parent, child, order_list: list[str]) -> None:
    """严格按 OOXML Schema 子元素顺序将 child 插入 parent（先移除同名旧元素）。"""
    child_local = child.tag.split("}")[-1]
    for old in list(parent):
        if old.tag.split("}")[-1] == child_local:
            parent.remove(old)

    try:
        target_rank = order_list.index(child_local)
    except ValueError:
        parent.append(child)
        return

    for idx, existing in enumerate(list(parent)):
        ex_local = existing.tag.split("}")[-1]
        try:
            ex_rank = order_list.index(ex_local)
        except ValueError:
            continue
        if ex_rank > target_rank:
            parent.insert(idx, child)
            return
    parent.append(child)


def set_run_font(
    run,
    *,
    east_asia: str = BODY_FONT_EAST_ASIA,
    ascii_font: str = BODY_FONT_ASCII,
    size_pt: float | None = None,
    bold: bool | None = None,
    italic: bool | None = None,
    color_rgb: tuple[int, int, int] | None = None,
) -> None:
    """为单个 Run 统一配置中英文字体、字号、加粗与颜色。"""
    run.font.name = ascii_font
    rpr = run._r.get_or_add_rPr()
    rfonts = rpr.find(qn("w:rFonts"))
    if rfonts is None:
        rfonts = OxmlElement("w:rFonts")
        insert_ooxml_ordered(rpr, rfonts, RPR_ORDER)
    rfonts.set(qn("w:ascii"), ascii_font)
    rfonts.set(qn("w:hAnsi"), ascii_font)
    rfonts.set(qn("w:eastAsia"), east_asia)
    rfonts.set(qn("w:cs"), ascii_font)
    if size_pt is not None:
        run.font.size = Pt(size_pt)
    if bold is not None:
        run.bold = bold
    if italic is not None:
        run.italic = italic
    if color_rgb is not None:
        run.font.color.rgb = RGBColor(*color_rgb)


def configure_style_font(style, east_asia: str, ascii_font: str, size_pt: float, bold: bool = False) -> None:
    """为 Word 内置样式配置字体与字号。"""
    style.font.name = ascii_font
    style.font.size = Pt(size_pt)
    style.font.bold = bold
    rpr = style._element.get_or_add_rPr()
    rfonts = rpr.find(qn("w:rFonts"))
    if rfonts is None:
        rfonts = OxmlElement("w:rFonts")
        insert_ooxml_ordered(rpr, rfonts, RPR_ORDER)
    rfonts.set(qn("w:ascii"), ascii_font)
    rfonts.set(qn("w:hAnsi"), ascii_font)
    rfonts.set(qn("w:eastAsia"), east_asia)
    rfonts.set(qn("w:cs"), ascii_font)


def set_paragraph_shading_and_border(
    para,
    *,
    fill_hex: str = "F5F5F5",
    border_hex: str = "CCCCCC",
    left_only: bool = False,
) -> None:
    """严格按 w:pPr Schema 顺序设置底纹与边框（pBdr 位于 shd 之前）。"""
    ppr = para._p.get_or_add_pPr()
    if left_only:
        pbdr = parse_xml(
            f'<w:pBdr {nsdecls("w")}>'
            f'  <w:left w:val="single" w:sz="18" w:space="6" w:color="{border_hex}"/>'
            f'</w:pBdr>'
        )
    else:
        pbdr = parse_xml(
            f'<w:pBdr {nsdecls("w")}>'
            f'  <w:top w:val="single" w:sz="4" w:space="4" w:color="{border_hex}"/>'
            f'  <w:left w:val="single" w:sz="4" w:space="6" w:color="{border_hex}"/>'
            f'  <w:bottom w:val="single" w:sz="4" w:space="4" w:color="{border_hex}"/>'
            f'  <w:right w:val="single" w:sz="4" w:space="6" w:color="{border_hex}"/>'
            f'</w:pBdr>'
        )
    shd = parse_xml(f'<w:shd {nsdecls("w")} w:val="clear" w:color="auto" w:fill="{fill_hex}"/>')
    insert_ooxml_ordered(ppr, pbdr, PPR_ORDER)
    insert_ooxml_ordered(ppr, shd, PPR_ORDER)


def add_field(para, field_instr: str, placeholder_text: str = "") -> None:
    """向段落插入原生 Word 域代码（用于 TOC、PAGE、NUMPAGES）。"""
    r_begin = para.add_run()
    set_run_font(r_begin, size_pt=10.5)
    fld_begin = OxmlElement("w:fldChar")
    fld_begin.set(qn("w:fldCharType"), "begin")
    r_begin._r.append(fld_begin)

    r_instr = para.add_run()
    instr = OxmlElement("w:instrText")
    instr.set(qn("xml:space"), "preserve")
    instr.text = f" {field_instr} "
    r_instr._r.append(instr)

    r_sep = para.add_run()
    fld_sep = OxmlElement("w:fldChar")
    fld_sep.set(qn("w:fldCharType"), "separate")
    r_sep._r.append(fld_sep)

    if placeholder_text:
        r_text = para.add_run(placeholder_text)
        set_run_font(r_text, size_pt=10.5, color_rgb=(100, 100, 100))

    r_end = para.add_run()
    fld_end = OxmlElement("w:fldChar")
    fld_end.set(qn("w:fldCharType"), "end")
    r_end._r.append(fld_end)


def enable_update_fields_on_open(doc: Document) -> None:
    """在 settings.xml 中开启打开时自动更新目录与页码域。"""
    settings = doc.settings.element
    for child in settings.findall(qn("w:updateFields")):
        settings.remove(child)
    el = OxmlElement("w:updateFields")
    el.set(qn("w:val"), "true")
    settings.append(el)


def apply_section_page_setup(section, landscape: bool) -> None:
    """严格按模板实测规格配置纵向或横向 A4 页面尺寸、边距及页眉页脚距。"""
    section.header_distance = Pt(HEADER_DIST_PT)
    section.footer_distance = Pt(FOOTER_DIST_PT)
    if landscape:
        section.orientation = WD_ORIENT.LANDSCAPE
        section.page_width = Pt(A4_H_PT)
        section.page_height = Pt(A4_W_PT)
        section.top_margin = Pt(LANDSCAPE_TOP_PT)
        section.bottom_margin = Pt(LANDSCAPE_BOTTOM_PT)
        section.left_margin = Pt(LANDSCAPE_LEFT_PT)
        section.right_margin = Pt(LANDSCAPE_RIGHT_PT)
    else:
        section.orientation = WD_ORIENT.PORTRAIT
        section.page_width = Pt(A4_W_PT)
        section.page_height = Pt(A4_H_PT)
        section.top_margin = Pt(PORTRAIT_TOP_PT)
        section.bottom_margin = Pt(PORTRAIT_BOTTOM_PT)
        section.left_margin = Pt(PORTRAIT_LEFT_PT)
        section.right_margin = Pt(PORTRAIT_RIGHT_PT)


def add_page_number_footer(section) -> None:
    """在页脚居中插入原生页码域（— X / Y —）。"""
    footer = section.footer
    footer.is_linked_to_previous = False
    p = footer.paragraphs[0]
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.space_before = Pt(0)
    p.paragraph_format.space_after = Pt(0)
    r1 = p.add_run("— ")
    set_run_font(r1, size_pt=9.5)
    add_field(p, "PAGE", "1")
    r2 = p.add_run(" / ")
    set_run_font(r2, size_pt=9.5)
    add_field(p, "NUMPAGES", "1")
    r3 = p.add_run(" —")
    set_run_font(r3, size_pt=9.5)


def set_table_borders_and_layout(table, total_width_dxa: int, col_widths_dxa: list[int]) -> None:
    """严格按 w:tblPr Schema 顺序设置细黑边框、固定列宽与单元格内边距，防越界。"""
    tbl_pr = table._tbl.tblPr

    tbl_w = OxmlElement("w:tblW")
    tbl_w.set(qn("w:w"), str(total_width_dxa))
    tbl_w.set(qn("w:type"), "dxa")

    borders = parse_xml(
        f'<w:tblBorders {nsdecls("w")}>'
        f'  <w:top w:val="single" w:sz="6" w:space="0" w:color="222222"/>'
        f'  <w:left w:val="single" w:sz="4" w:space="0" w:color="444444"/>'
        f'  <w:bottom w:val="single" w:sz="6" w:space="0" w:color="222222"/>'
        f'  <w:right w:val="single" w:sz="4" w:space="0" w:color="444444"/>'
        f'  <w:insideH w:val="single" w:sz="4" w:space="0" w:color="666666"/>'
        f'  <w:insideV w:val="single" w:sz="4" w:space="0" w:color="666666"/>'
        f'</w:tblBorders>'
    )

    tbl_layout = OxmlElement("w:tblLayout")
    tbl_layout.set(qn("w:type"), "fixed")

    cell_mar = parse_xml(
        f'<w:tblCellMar {nsdecls("w")}>'
        f'  <w:top w:w="50" w:type="dxa"/>'
        f'  <w:left w:w="75" w:type="dxa"/>'
        f'  <w:bottom w:w="50" w:type="dxa"/>'
        f'  <w:right w:w="75" w:type="dxa"/>'
        f'</w:tblCellMar>'
    )

    for el in (tbl_w, borders, tbl_layout, cell_mar):
        insert_ooxml_ordered(tbl_pr, el, TBLPR_ORDER)

    old_grid = table._tbl.find(qn("w:tblGrid"))
    if old_grid is not None:
        table._tbl.remove(old_grid)
    grid = OxmlElement("w:tblGrid")
    for w in col_widths_dxa:
        gc = OxmlElement("w:gridCol")
        gc.set(qn("w:w"), str(w))
        grid.append(gc)
    tbl_pr.addnext(grid)

    for row in table.rows:
        for idx, cell in enumerate(row.cells):
            tc_pr = cell._tc.get_or_add_tcPr()
            tc_w = OxmlElement("w:tcW")
            tc_w.set(qn("w:w"), str(col_widths_dxa[idx]))
            tc_w.set(qn("w:type"), "dxa")
            insert_ooxml_ordered(tc_pr, tc_w, TCPR_ORDER)


def mark_row_header(row, keep_with_next: bool = True) -> None:
    """设置表头跨页重复（w:tblHeader）、浅灰底纹（按 w:tcPr Schema 顺序位于 vAlign 前），并与首行数据同页防孤立表头。"""
    tr_pr = row._tr.get_or_add_trPr()
    tr_pr.append(OxmlElement("w:tblHeader"))
    tr_pr.append(OxmlElement("w:cantSplit"))
    for cell in row.cells:
        tc_pr = cell._tc.get_or_add_tcPr()
        shd = parse_xml(f'<w:shd {nsdecls("w")} w:val="clear" w:color="auto" w:fill="EAECEF"/>')
        insert_ooxml_ordered(tc_pr, shd, TCPR_ORDER)
        if keep_with_next:
            for p in cell.paragraphs:
                p.paragraph_format.keep_with_next = True


def mark_row_cant_split(row) -> None:
    """禁止单个表格行跨页劈裂。"""
    tr_pr = row._tr.get_or_add_trPr()
    tr_pr.append(OxmlElement("w:cantSplit"))


def visual_len(text: str) -> int:
    """估算字符串视觉等宽列数（非 ASCII 字符按 2 列计）。"""
    return sum(2 if ord(ch) > 127 else 1 for ch in text)


def insert_identifier_breaks(text: str) -> str:
    """在 :: 和 / 后插入零宽换行点，使长标识符/文件路径在窄列中安全折行不拆词。"""
    text = text.replace("::", "::\u200b")
    text = re.sub(r"/(?!\u200b)", "/\u200b", text)
    return text


def soft_wrap_code_line(line: str, max_cols: int = 74) -> list[str]:
    """智能折行超长代码行：优先在空格、逗号、分号、括号、运算符后断行，杜绝单词中间截断。"""
    expanded = line.replace("\t", "    ")
    if visual_len(expanded) <= max_cols:
        return [expanded]

    leading_spaces = len(expanded) - len(expanded.lstrip(" "))
    cont_indent = " " * min(leading_spaces + 2, 12)
    break_after_chars = set(" ,;()[]{}*/=+-&|:<>?、，；：。")

    result: list[str] = []
    rest = expanded
    first = True
    while visual_len(rest) > max_cols:
        limit = max_cols if first else max(24, max_cols - len(cont_indent))
        w = 0
        cut = 0
        for i, ch in enumerate(rest):
            cw = 2 if ord(ch) > 127 else 1
            if w + cw > limit:
                break
            w += cw
            cut = i + 1

        if cut <= 0:
            cut = 1

        best = -1
        min_keep = max(1, cut // 3)
        for pos in range(cut, min_keep, -1):
            prev_ch = rest[pos - 1]
            cur_ch = rest[pos] if pos < len(rest) else ""
            if prev_ch in break_after_chars:
                if prev_ch in "=!<>&|:/-" and cur_ch in "=>&|:/":
                    continue
                best = pos
                break
            if ord(prev_ch) > 127 and ord(cur_ch) <= 127:
                best = pos
                break

        split_at = best if best > 0 else cut
        piece = rest[:split_at].rstrip()
        if not piece:
            piece = rest[:cut]
            split_at = cut
        result.append(piece if first else (cont_indent + piece))
        rest = rest[split_at:].lstrip(" ")
        first = False
        if not rest:
            break

    if rest:
        result.append(rest if first else (cont_indent + rest))
    return result


# ============================================================================
# Markdown 二级标题切片工具（不修改源 Markdown 文件）
# ============================================================================

def split_markdown_by_h2(md_text: str) -> tuple[str, list[tuple[str, str]]]:
    """将 Markdown 文档按 ## 二级标题切分为 (导语, [(h2标题, 小节全文), ...])。"""
    lines = md_text.splitlines()
    preamble: list[str] = []
    sections: list[tuple[str, list[str]]] = []
    in_fence = False
    cur_title: str | None = None
    cur_lines: list[str] = []

    for ln in lines:
        stripped = ln.strip()
        if stripped.startswith("```") or stripped.startswith("~~~"):
            in_fence = not in_fence
        if not in_fence and re.match(r"^##\s+", ln) and not re.match(r"^###", ln):
            if cur_title is not None:
                sections.append((cur_title, cur_lines))
            cur_title = re.sub(r"^##\s+", "", ln).strip()
            cur_lines = [ln]
            continue
        if cur_title is None:
            # 跳过顶层 H1 标题（由组装层统一输出模板一级/二级标题）
            if not in_fence and re.match(r"^#\s+", ln) and not re.match(r"^##", ln):
                continue
            preamble.append(ln)
        else:
            cur_lines.append(ln)

    if cur_title is not None:
        sections.append((cur_title, cur_lines))

    return "\n".join(preamble).strip(), [(t, "\n".join(ls).strip()) for t, ls in sections]


def strip_first_h2_line(sec_md: str) -> str:
    """移除切片小节首行的 ## 标题，保留小节正文与内部 ### 子标题。"""
    lines = sec_md.splitlines()
    if lines and re.match(r"^##\s+", lines[0]):
        return "\n".join(lines[1:]).lstrip("\n")
    return sec_md


def extract_h2_section(md_text: str, prefix: str) -> str:
    """按前缀提取指定 ## 小节全文，找不到时直接报错。"""
    _, secs = split_markdown_by_h2(md_text)
    for title, body in secs:
        if title.startswith(prefix):
            return body
    raise RuntimeError(f"未能找到以 {prefix!r} 开头的二级标题小节")


def split_design_03_into_template_three(md_text: str) -> tuple[str, str, str]:
    """将 B/03-design.md 完整无遗漏地映射归入模板指定的 3 个 H2，并按出现顺序重编号为 3.1–3.6：
    1) 系统的总体结构（导语 + 3.1 总体架构文字 + 3.2 双档位与合龙 + architecture.svg 横向页，避免图前近空页）
    2) 主要功能模块的设计（3.3 一趟扫描 + 3.4 模块边界与接口契约 + 3.5 全局溯源 DAG）
    3) 系统运行流程（3.6 端到端管线文字 + 可复现命令 + runtime_flow.svg 横向页，避免图后近空页）
    """
    preamble, secs = split_markdown_by_h2(md_text)
    by_prefix = {t.split()[0]: body for t, body in secs}

    # 将原 3.1 按「两条源语言管线」分为总体架构与端到端流程两段，并分离两张宽图以便文字优先成页
    s31_body = strip_first_h2_line(by_prefix["3.1"])
    s31_lines = s31_body.splitlines()
    split_idx = None
    for idx, ln in enumerate(s31_lines):
        if "两条源语言管线" in ln:
            split_idx = idx
            break
    if split_idx is None:
        arch_raw = s31_body
        flow_raw = ""
    else:
        arch_raw = "\n".join(s31_lines[:split_idx]).strip()
        flow_raw = "\n".join(s31_lines[split_idx:]).strip()

    def split_img_lines(block: str, img_key: str) -> tuple[str, str]:
        text_lns: list[str] = []
        img_lns: list[str] = []
        for ln in block.splitlines():
            if img_key in ln and ln.strip().startswith("!["):
                img_lns.append(ln.strip())
            else:
                text_lns.append(ln)
        return "\n".join(text_lns).strip(), "\n".join(img_lns).strip()

    arch_text, arch_img = split_img_lines(arch_raw, "architecture.svg")
    flow_text, flow_img = split_img_lines(flow_raw, "runtime_flow.svg")

    def renumber_h3(sec_md: str, new_num: str) -> str:
        return re.sub(r"^##\s+3\.\d+\s+", f"### {new_num} ", sec_md, count=1)

    s31_sec = f"### 3.1 系统总体架构与分层视图\n\n{arch_text}" if arch_text else ""
    s32_sec = renumber_h3(by_prefix["3.5"], "3.2")
    part_arch = "\n\n".join(x for x in (preamble, s31_sec, s32_sec, arch_img) if x)

    s33_sec = renumber_h3(by_prefix["3.2"], "3.3")
    s34_sec = renumber_h3(by_prefix["3.3"], "3.4")
    s35_sec = renumber_h3(by_prefix["3.4"], "3.5")
    part_modules = "\n\n".join((s33_sec, s34_sec, s35_sec))

    s36_sec = f"### 3.6 端到端编译与运行管线\n\n{flow_text}" if flow_text else ""
    repro = ""
    for t, body in secs:
        if "可复现命令" in t:
            repro = re.sub(r"^##\s+", "### ", body, count=1)
            break
    part_flow = "\n\n".join(x for x in (s36_sec, repro, flow_img) if x)
    return part_arch, part_modules, part_flow


# ============================================================================
# SVG 转 300 dpi PNG（优先 Inkscape，严禁使用 cairosvg）
# ============================================================================

def find_inkscape() -> str | None:
    found = shutil.which("inkscape")
    if found:
        return found
    for cand in (
        r"D:\Program Files\Inkscape\bin\inkscape.exe",
        r"C:\Program Files\Inkscape\bin\inkscape.exe",
    ):
        if Path(cand).is_file():
            return cand
    return None


def find_edge_or_chrome() -> str | None:
    for cand in (
        shutil.which("msedge"),
        shutil.which("chrome"),
        r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
        r"C:\Program Files\Microsoft\Edge\Application\msedge.exe",
        r"C:\Program Files\Google\Chrome\Application\chrome.exe",
    ):
        if cand and Path(cand).is_file():
            return cand
    return None


def render_svg_to_png(svg_path: Path, cache_dir: Path) -> Path:
    """将 SVG 矢量图光栅化为 300 dpi 白底 PNG，按内容哈希缓存至 --out 子目录。"""
    cache_dir.mkdir(parents=True, exist_ok=True)
    digest = hashlib.sha256(svg_path.read_bytes()).hexdigest()[:12]
    png_path = cache_dir / f"{svg_path.stem}_{digest}.png"
    if png_path.is_file() and png_path.stat().st_size > 0:
        return png_path

    inkscape = find_inkscape()
    if inkscape:
        cmd = [
            inkscape,
            str(svg_path),
            "--export-type=png",
            f"--export-filename={png_path}",
            "--export-dpi=300",
            "--export-background=#ffffff",
            "--export-background-opacity=1.0",
        ]
        proc = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
        if proc.returncode != 0 or not png_path.is_file():
            raise RuntimeError(
                f"Inkscape 渲染 SVG 失败：{svg_path}\nstdout:\n{proc.stdout}\nstderr:\n{proc.stderr}"
            )
    else:
        browser = find_edge_or_chrome()
        if not browser:
            raise RuntimeError(
                f"未检测到 Inkscape 或 Edge/Chrome，无法高质量光栅化 SVG（已禁用 cairosvg）：{svg_path}"
            )
        svg_text = svg_path.read_text(encoding="utf-8")
        m = re.search(r'width="(\d+(?:\.\d+)?)"[^>]*height="(\d+(?:\.\d+)?)"', svg_text)
        w = int(float(m.group(1))) if m else 1200
        h = int(float(m.group(2))) if m else 800
        cmd = [
            browser,
            "--headless",
            "--disable-gpu",
            "--force-device-scale-factor=3",
            f"--window-size={w},{h}",
            f"--screenshot={png_path}",
            svg_path.as_uri(),
        ]
        proc = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
        if proc.returncode != 0 or not png_path.is_file():
            raise RuntimeError(f"浏览器无头渲染 SVG 失败：{svg_path}\n{proc.stderr}")

    with Image.open(png_path) as im:
        if im.width <= 0 or im.height <= 0:
            raise RuntimeError(f"生成的 PNG 尺寸异常：{png_path}")
    return png_path


# ============================================================================
# --final 终稿闸门检查
# ============================================================================

def check_final_gates(repo_root: Path, cover: dict[str, object]) -> list[str]:
    """扫描终稿阻断条件，返回未解决项列表。"""
    issues: list[str] = []

    for key, label in (
        ("class", "封面「班级」"),
        ("advisor", "封面「指导老师」"),
        ("location", "封面「课设地点」"),
        ("period", "封面「课设时间」"),
        ("date", "封面「日期」"),
    ):
        val = str(cover.get(key, "")).strip()
        if not val or "___" in val:
            issues.append(f"{label} 尚未填写（当前仍为空白横线，请通过 --cover cover.json 提供）")

    blocked_markers = (
        ("待本人填写", "成员心得占位未填写"),
        ("待钱梓恒本人核改确认", "钱梓恒心得尚未本人确认"),
        ("SYNC_AFTER_U1", "含待 U1 合并后同步的最新实测注记"),
        ("待后续主干模块状态修正合入后同步", "含待同步的 pl0 doctor 输出标记"),
        ("待 U1 合并后同步最新计数", "含待 U1 合并后同步的 ctest 计数"),
    )
    placeholder_guide_re = re.compile(r"请.{1,8}本人在此处撰写")

    for rel in ALL_SOURCE_FILES:
        p = repo_root / rel
        if not p.is_file():
            issues.append(f"缺少章节源文件：{rel}")
            continue
        text = p.read_text(encoding="utf-8")
        for lineno, line in enumerate(text.splitlines(), 1):
            for marker, reason in blocked_markers:
                if marker in line:
                    issues.append(f"{rel}:{lineno} — {reason}（命中「{marker}」）")
            if placeholder_guide_re.search(line):
                issues.append(f"{rel}:{lineno} — 含成员心得占位引导语（请……本人在此处撰写）")
    return issues


# ============================================================================
# 链接格式化与 Word 渲染器
# ============================================================================

def clean_inline_latex(text: str) -> str:
    """将正文偶现的行内 LaTeX 数学片段 $...$ 转为干净纸面 Unicode 排版文本。"""
    def repl(m: re.Match[str]) -> str:
        inner = m.group(1)
        inner = inner.replace(r"\log", "log").replace(r"\times", "×")
        inner = inner.replace(r"\le", "≤").replace(r"\ge", "≥")
        inner = inner.replace(r"\ne", "≠").replace(r"\to", "→")
        return inner

    return re.sub(r"\$([^$\n]+)\$", repl, text)


def resolve_link_display(
    href: str,
    raw_label: str,
    md_path: Path,
    repo_root: Path,
    next_text: str,
) -> tuple[str | None, str, bool]:
    """解析 Markdown 链接的纸面呈现方案。

    返回 (replacement_text_or_none, suffix_text, is_d13_link)：
      - 若 replacement_text 不为 None，则用其替换链接显示文字，消除纸面 ../ 与 %E7% 编码；
      - 若为 None，则保留原始内联子 token 并按需附加 suffix_text。
    """
    href_dec = unquote(href.strip())
    label_dec = unquote(raw_label.strip()).strip("`")

    m_pr = re.fullmatch(r"https?://github\.com/[^/]+/[^/]+/pull/(\d+)(?:#.*)?", href_dec)
    if m_pr:
        pr_no = m_pr.group(1)
        if re.search(rf"(?:PR\s*)?#{pr_no}\b", label_dec, re.I):
            return None, "", False
        return None, f"（PR #{pr_no}）", False

    if href_dec.startswith("http://") or href_dec.startswith("https://"):
        if href_dec in label_dec:
            return None, "", False
        return None, f"（{href_dec}）", False

    if href_dec.startswith("#"):
        return None, "", False

    target_no_anchor = href_dec.split("#", 1)[0]
    if not target_no_anchor:
        return None, "", False

    resolved = (md_path.parent / target_no_anchor).resolve()
    try:
        rel = unquote(resolved.relative_to(repo_root).as_posix())
    except ValueError:
        return None, "", False

    is_d13 = rel == "docs/report/D/13-test.md"
    label_is_path = (
        "../" in label_dec
        or label_dec.endswith(".md")
        or label_dec.endswith(".txt")
        or "/" in label_dec
    )

    if rel in INTERNAL_REPORT_LABELS:
        chap_lbl = INTERNAL_REPORT_LABELS[rel]
        if label_is_path:
            # 如后续紧跟「13.3 节」或「13.4 节」，合写为「第 13 章 13.4.3 节」避免重复
            if is_d13 and re.match(r"^\s*13\.[34]\s*节", next_text):
                return "第 13 章", "", True
            return chap_lbl, "", is_d13
        if chap_lbl.strip("「」") in label_dec:
            return None, "", is_d13
        return None, f"（见{chap_lbl}）", is_d13

    # 指向仓库其他文件（如 docs/worklog/A.md、docs/error-codes.md、docs/report/D/答辩讲解.txt）
    if label_is_path or "%" in raw_label:
        return rel, "", False
    if label_dec == rel or label_dec == Path(rel).name or rel.endswith("/" + label_dec):
        return None, "", False
    return None, f"（见仓库 {rel}）", False


def rewrite_d_section_crossrefs(text: str) -> str:
    """将正文指向 D/13-test.md 内部 13.3/13.4 节的引用动态换算为 13.4.3/13.4.4 节。"""
    text = re.sub(r"(?<=[\s）章])13\.3(\s*节)", r"13.4.3\1", text)
    text = re.sub(r"(?<=[\s）章])13\.4(\s*节)", r"13.4.4\1", text)
    text = re.sub(r"^(\s*)13\.3(\s*节)", r"\g<1>13.4.3\2", text)
    text = re.sub(r"^(\s*)13\.4(\s*节)", r"\g<1>13.4.4\2", text)
    return text


class DocxReportBuilder:
    """按老师最新模板将全组 Markdown 报告确定性渲染为规范 Word 文档。"""

    def __init__(self, repo_root: Path, cache_dir: Path, cover: dict[str, object]) -> None:
        self.repo_root = repo_root
        self.cache_dir = cache_dir
        self.cover = cover
        self.doc = Document()
        self.md = MarkdownIt("commonmark").enable("table").enable("strikethrough")
        self.fig_counter = 0
        self.in_landscape = False
        self.at_fresh_page = True
        self.last_text_para = None

        self._setup_base_document()

    def _setup_base_document(self) -> None:
        cp = self.doc.core_properties
        cp.author = "PL/0 Lens 课程设计小组"
        cp.title = "《编译原理》课程设计 实验报告书"
        cp.subject = "PL/0 Lens 编译系统课程设计报告"
        cp.last_modified_by = "PL/0 Lens build_docx.py"
        cp.created = FIXED_DT
        cp.modified = FIXED_DT
        cp.revision = 1

        enable_update_fields_on_open(self.doc)

        sec = self.doc.sections[0]
        apply_section_page_setup(sec, landscape=False)
        sec.different_first_page_header_footer = True
        add_page_number_footer(sec)

        normal = self.doc.styles["Normal"]
        configure_style_font(normal, BODY_FONT_EAST_ASIA, BODY_FONT_ASCII, 12.0, bold=False)
        normal.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
        normal.paragraph_format.line_spacing = Pt(18.0)
        normal.paragraph_format.space_before = Pt(0)
        normal.paragraph_format.space_after = Pt(4)

        heading_specs = [
            ("Heading 1", 15.0, 12.0, 8.0, True),
            ("Heading 2", 14.0, 10.0, 6.0, True),
            ("Heading 3", 12.5, 8.0, 4.0, True),
            ("Heading 4", 12.0, 6.0, 3.0, True),
        ]
        for style_name, sz, sb, sa, is_bold in heading_specs:
            st = self.doc.styles[style_name]
            configure_style_font(st, BODY_FONT_EAST_ASIA, BODY_FONT_ASCII, sz, bold=is_bold)
            st.font.color.rgb = RGBColor(0x11, 0x11, 0x11)
            st.paragraph_format.space_before = Pt(sb)
            st.paragraph_format.space_after = Pt(sa)
            st.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
            st.paragraph_format.line_spacing = Pt(max(18.0, sz * 1.35))
            st.paragraph_format.keep_with_next = True

    def add_cover_page(self) -> None:
        """严格复刻老师最新模板封面：36pt 双行居中不加粗 + 空 3 行 + 16pt 120pt 缩进 5 字段 + 空 3 行 + 16pt 日期。"""
        for line in ("《编译原理》课程设计", "实验报告书"):
            p = self.doc.add_paragraph()
            p.alignment = WD_ALIGN_PARAGRAPH.CENTER
            p.paragraph_format.line_spacing_rule = WD_LINE_SPACING.SINGLE
            p.paragraph_format.space_before = Pt(6)
            p.paragraph_format.space_after = Pt(6)
            r = p.add_run(line)
            set_run_font(r, size_pt=36.0, bold=False)

        for _ in range(3):
            p_sp = self.doc.add_paragraph()
            p_sp.alignment = WD_ALIGN_PARAGRAPH.CENTER
            p_sp.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
            p_sp.paragraph_format.line_spacing = Pt(24)
            p_sp.paragraph_format.space_after = Pt(0)

        def add_template_field(label: str, value: str, *, val_size: float = 16.0, left_pt: float = 0.0, first_pt: float = 120.0) -> None:
            p = self.doc.add_paragraph()
            p.paragraph_format.left_indent = Pt(left_pt)
            p.paragraph_format.first_line_indent = Pt(first_pt)
            p.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
            p.paragraph_format.line_spacing = Pt(28)
            p.paragraph_format.space_before = Pt(2)
            p.paragraph_format.space_after = Pt(2)
            if label:
                r_lbl = p.add_run(label)
                set_run_font(r_lbl, size_pt=16.0, bold=False)
            r_val = p.add_run(value)
            set_run_font(r_val, size_pt=val_size, bold=False)

        add_template_field("班    级：", str(self.cover["class"]))

        sid = self.cover.get("student_id")
        if isinstance(sid, list) and sid:
            # 120pt + 「学    号：」(约64pt) = 184pt；后续行精确垂直对齐至冒号后
            add_template_field("学    号：", str(sid[0]), val_size=14.0, left_pt=0.0, first_pt=120.0)
            for extra in sid[1:]:
                add_template_field("", str(extra), val_size=14.0, left_pt=184.0, first_pt=0.0)
        else:
            add_template_field("学    号：", str(sid or ""))

        add_template_field("指导老师：", str(self.cover["advisor"]))
        add_template_field("课设地点：", str(self.cover["location"]))
        add_template_field("课设时间：", str(self.cover["period"]))

        for _ in range(3):
            p_sp = self.doc.add_paragraph()
            p_sp.alignment = WD_ALIGN_PARAGRAPH.CENTER
            p_sp.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
            p_sp.paragraph_format.line_spacing = Pt(24)
            p_sp.paragraph_format.space_after = Pt(0)

        p_date = self.doc.add_paragraph()
        p_date.alignment = WD_ALIGN_PARAGRAPH.CENTER
        p_date.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
        p_date.paragraph_format.line_spacing = Pt(24)
        r_date = p_date.add_run(str(self.cover["date"]))
        set_run_font(r_date, size_pt=16.0, bold=False)
        self.at_fresh_page = False

    def add_toc_page(self) -> None:
        """严格复刻模板目录页：标题「目  录」（15pt 居中、楷体_GB2312、不加粗）+ Word 原生目录域。"""
        p_title = self.doc.add_paragraph()
        p_title.alignment = WD_ALIGN_PARAGRAPH.CENTER
        p_title.paragraph_format.page_break_before = True
        p_title.paragraph_format.space_before = Pt(6)
        p_title.paragraph_format.space_after = Pt(12)
        p_title.paragraph_format.keep_with_next = True
        r_t = p_title.add_run("目  录")
        set_run_font(r_t, size_pt=15.0, bold=False)

        p_toc = self.doc.add_paragraph()
        p_toc.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
        p_toc.paragraph_format.line_spacing = Pt(18.0)
        add_field(
            p_toc,
            'TOC \\o "1-3" \\h \\z \\u',
            "（请在 Microsoft Word 中右键单击此处选择「更新域」以自动填充全部章节页码）",
        )
        self.at_fresh_page = False

    def _switch_orientation(self, landscape: bool) -> None:
        if self.in_landscape == landscape:
            return
        sec = self.doc.add_section(WD_SECTION.NEW_PAGE)
        apply_section_page_setup(sec, landscape=landscape)
        sec.different_first_page_header_footer = False
        add_page_number_footer(sec)
        self.in_landscape = landscape
        self.at_fresh_page = True
        self.last_text_para = None

    def add_h1(self, title: str, *, landscape: bool = False) -> None:
        """添加一个模板一级标题（Heading 1），自动确保正确页面方向且无重复空白页。"""
        self._switch_orientation(landscape)
        h = self.doc.add_heading("", level=1)
        if not self.at_fresh_page:
            h.paragraph_format.page_break_before = True
        r = h.add_run(title)
        set_run_font(r, size_pt=15.0, bold=True)
        self.at_fresh_page = False
        self.last_text_para = h

    def add_h2(self, title: str, *, owner: str | None = None, page_break_before: bool = False) -> None:
        """添加一个二级标题（Heading 2），可选段前分页与负责人行。"""
        h = self.doc.add_heading("", level=2)
        if page_break_before and not self.at_fresh_page:
            h.paragraph_format.page_break_before = True
        r = h.add_run(title)
        set_run_font(r, size_pt=14.0, bold=True)
        self.at_fresh_page = False
        self.last_text_para = h
        if owner:
            p_own = self.doc.add_paragraph()
            p_own.paragraph_format.space_before = Pt(0)
            p_own.paragraph_format.space_after = Pt(5)
            p_own.paragraph_format.keep_with_next = True
            r_own = p_own.add_run(f"负责人：{owner}")
            set_run_font(r_own, size_pt=10.5, bold=True, color_rgb=(0x44, 0x44, 0x44))
            self.last_text_para = p_own

    def _render_inline_tokens(
        self,
        para,
        children: list[Token],
        md_path: Path,
        *,
        base_size_pt: float = 12.0,
        base_bold: bool = False,
        base_italic: bool = False,
        break_identifiers: bool = False,
    ) -> None:
        bold = base_bold
        italic = base_italic
        strike = False
        last_link_was_d13 = False

        idx = 0
        n = len(children)
        while idx < n:
            tok = children[idx]
            t = tok.type
            if t == "link_open":
                href = tok.attrGet("href") or ""
                # 收集当前链接内部的全部 token 直到匹配的 link_close
                inner: list[Token] = []
                depth = 1
                j = idx + 1
                while j < n and depth > 0:
                    if children[j].type == "link_open":
                        depth += 1
                    elif children[j].type == "link_close":
                        depth -= 1
                        if depth == 0:
                            break
                    inner.append(children[j])
                    j += 1

                raw_label = "".join(c.content for c in inner if c.content).strip()
                next_txt = ""
                if j + 1 < n and children[j + 1].type == "text":
                    next_txt = children[j + 1].content

                repl_text, suffix, is_d13 = resolve_link_display(
                    href, raw_label, md_path, self.repo_root, next_txt
                )
                if repl_text is not None:
                    out_txt = insert_identifier_breaks(repl_text) if break_identifiers else repl_text
                    is_repo_path = "/" in repl_text and not repl_text.startswith("「")
                    r = para.add_run(out_txt)
                    if is_repo_path:
                        set_run_font(
                            r,
                            east_asia=CODE_FONT_EAST_ASIA,
                            ascii_font=CODE_FONT_ASCII,
                            size_pt=max(8.0, base_size_pt - 1.2),
                            bold=bold,
                            italic=italic,
                            color_rgb=(0x1F, 0x23, 0x28),
                        )
                    else:
                        set_run_font(r, size_pt=base_size_pt, bold=bold, italic=italic)
                    if strike:
                        r.font.strike = True
                else:
                    self._render_inline_tokens(
                        para,
                        inner,
                        md_path,
                        base_size_pt=base_size_pt,
                        base_bold=bold,
                        base_italic=italic,
                        break_identifiers=break_identifiers,
                    )
                    if suffix:
                        suf_txt = insert_identifier_breaks(suffix) if break_identifiers else suffix
                        r = para.add_run(suf_txt)
                        set_run_font(r, size_pt=max(8.0, base_size_pt - 1.0), color_rgb=(0x55, 0x55, 0x55))

                last_link_was_d13 = is_d13
                idx = j + 1
                continue

            if t == "text":
                txt = clean_inline_latex(tok.content)
                if last_link_was_d13:
                    txt = rewrite_d_section_crossrefs(txt)
                    last_link_was_d13 = False
                if break_identifiers:
                    txt = insert_identifier_breaks(txt)
                r = para.add_run(txt)
                set_run_font(r, size_pt=base_size_pt, bold=bold, italic=italic)
                if strike:
                    r.font.strike = True
            elif t == "code_inline":
                txt = unquote(tok.content) if "%" in tok.content else tok.content
                if break_identifiers:
                    txt = insert_identifier_breaks(txt)
                r = para.add_run(txt)
                set_run_font(
                    r,
                    east_asia=CODE_FONT_EAST_ASIA,
                    ascii_font=CODE_FONT_ASCII,
                    size_pt=max(8.0, base_size_pt - 1.2),
                    bold=bold,
                    italic=italic,
                    color_rgb=(0x1F, 0x23, 0x28),
                )
            elif t == "strong_open":
                bold = True
            elif t == "strong_close":
                bold = base_bold
            elif t == "em_open":
                italic = True
            elif t == "em_close":
                italic = base_italic
            elif t == "s_open":
                strike = True
            elif t == "s_close":
                strike = False
            elif t == "softbreak":
                r = para.add_run("")
                set_run_font(r, size_pt=base_size_pt)
            elif t == "hardbreak":
                para.add_run().add_break()
            elif t == "html_inline":
                raw = tok.content.strip()
                if re.fullmatch(r"<br\s*/?>", raw, re.I):
                    para.add_run().add_break()
                elif raw.startswith("<!--") and raw.endswith("-->"):
                    idx += 1
                    continue
                else:
                    raise RuntimeError(f"{md_path}: 不支持的内联 HTML 语法 -> {raw!r}")
            elif t == "image":
                src = tok.attrGet("src") or ""
                alt = tok.content or Path(src).stem
                self._insert_figure(src, alt, md_path, explicit_caption=None)
            else:
                raise RuntimeError(f"{md_path}: 遇到未知行内 Markdown 语法 token -> {t!r}")
            idx += 1

    def _insert_figure(
        self,
        src: str,
        alt: str,
        md_path: Path,
        explicit_caption: str | None = None,
    ) -> None:
        img_path = (md_path.parent / src).resolve()
        if not img_path.is_file():
            raise RuntimeError(f"{md_path}: 图片文件不存在 -> {src}（解析路径 {img_path}）")

        fname = img_path.name
        if fname in ELECTRONIC_ONLY_FIGURES:
            p_note = self.doc.add_paragraph()
            p_note.alignment = WD_ALIGN_PARAGRAPH.CENTER
            p_note.paragraph_format.space_before = Pt(6)
            p_note.paragraph_format.space_after = Pt(6)
            set_paragraph_shading_and_border(p_note, fill_hex="F7F7F7", border_hex="999999")
            r = p_note.add_run(
                f"【电子版高密度整图提示】{alt}（文件：{img_path.relative_to(self.repo_root).as_posix()}），"
                "因节点密度较高不强塞入纸质窄页，请查阅随附电子版或正文中对应的打印版局部图。"
            )
            set_run_font(r, size_pt=10.5, italic=True)
            self.at_fresh_page = False
            self.last_text_para = p_note
            return

        need_landscape = fname in LANDSCAPE_FIGURES
        was_landscape = self.in_landscape
        if need_landscape and not was_landscape:
            self._switch_orientation(True)

        if img_path.suffix.lower() == ".svg":
            raster_path = render_svg_to_png(img_path, self.cache_dir)
        else:
            raster_path = img_path

        with Image.open(raster_path) as im:
            px_w, px_h = im.size
        max_w_mm = LANDSCAPE_CONTENT_W_MM if self.in_landscape else PORTRAIT_CONTENT_W_MM
        max_h_mm = LANDSCAPE_MAX_IMG_H_MM if self.in_landscape else PORTRAIT_MAX_IMG_H_MM

        natural_w_mm = px_w / 300.0 * 25.4
        scale = min(max_w_mm / natural_w_mm, 1.0)
        disp_w_mm = max(min(natural_w_mm * scale, max_w_mm), min(max_w_mm, 95.0))
        if disp_w_mm > max_w_mm:
            disp_w_mm = max_w_mm
        disp_h_mm = disp_w_mm * (px_h / px_w)
        if disp_h_mm > max_h_mm:
            disp_h_mm = max_h_mm
            disp_w_mm = disp_h_mm * (px_w / px_h)

        p_img = self.doc.add_paragraph()
        p_img.alignment = WD_ALIGN_PARAGRAPH.CENTER
        p_img.paragraph_format.line_spacing_rule = WD_LINE_SPACING.SINGLE
        p_img.paragraph_format.space_before = Pt(6)
        p_img.paragraph_format.space_after = Pt(3)
        p_img.paragraph_format.keep_with_next = True
        p_img.add_run().add_picture(str(raster_path), width=Mm(disp_w_mm))

        p_cap = self.doc.add_paragraph()
        p_cap.alignment = WD_ALIGN_PARAGRAPH.CENTER
        p_cap.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
        p_cap.paragraph_format.line_spacing = Pt(15.0)
        p_cap.paragraph_format.space_before = Pt(0)
        p_cap.paragraph_format.space_after = Pt(8)
        self.fig_counter += 1
        cap_text = explicit_caption if explicit_caption else f"图 {self.fig_counter}　{alt}"
        r_cap = p_cap.add_run(cap_text)
        set_run_font(r_cap, size_pt=10.5, bold=False, color_rgb=(0x33, 0x33, 0x33))
        self.at_fresh_page = False
        self.last_text_para = p_cap

        if need_landscape and not was_landscape:
            self._switch_orientation(False)

    def _render_code_block(self, code_text: str) -> None:
        max_cols = 128 if self.in_landscape else 74
        raw_lines = code_text.rstrip("\n").splitlines()
        wrapped: list[str] = []
        for ln in raw_lines:
            wrapped.extend(soft_wrap_code_line(ln, max_cols=max_cols))
        if not wrapped:
            wrapped = [""]

        p = self.doc.add_paragraph()
        p.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
        p.paragraph_format.line_spacing = Pt(11.5)
        p.paragraph_format.space_before = Pt(4)
        p.paragraph_format.space_after = Pt(6)
        p.paragraph_format.left_indent = Mm(2)
        p.paragraph_format.right_indent = Mm(2)
        set_paragraph_shading_and_border(p, fill_hex="F6F8FA", border_hex="D0D7DE")

        for idx, ln in enumerate(wrapped):
            if idx > 0:
                p.add_run().add_break()
            r = p.add_run(ln)
            set_run_font(
                r,
                east_asia=CODE_FONT_EAST_ASIA,
                ascii_font=CODE_FONT_ASCII,
                size_pt=8.5,
                color_rgb=(0x1F, 0x23, 0x28),
            )
        self.at_fresh_page = False
        self.last_text_para = None

    def _render_md_table(self, tokens: list[Token], start: int, md_path: Path) -> int:
        rows_data: list[tuple[bool, list[list[Token]]]] = []
        i = start + 1
        in_thead = False
        cur_row: list[list[Token]] = []
        while i < len(tokens):
            tok = tokens[i]
            if tok.type == "table_close":
                break
            elif tok.type == "thead_open":
                in_thead = True
            elif tok.type == "thead_close":
                in_thead = False
            elif tok.type == "tr_open":
                cur_row = []
            elif tok.type == "tr_close":
                rows_data.append((in_thead, cur_row))
            elif tok.type in ("th_open", "td_open"):
                if i + 1 < len(tokens) and tokens[i + 1].type == "inline":
                    cur_row.append(tokens[i + 1].children or [])
                    i += 1
                else:
                    cur_row.append([])
            i += 1

        if not rows_data:
            return i + 1

        if self.last_text_para is not None:
            prev_txt = self.last_text_para.text.strip()
            if prev_txt and (prev_txt.endswith("：") or prev_txt.endswith(":") or len(prev_txt) <= 45):
                self.last_text_para.paragraph_format.keep_with_next = True

        ncols = max(len(r[1]) for r in rows_data)
        nrows = len(rows_data)
        header_texts = ["".join(c.content for c in cell if c.content).strip() for cell in rows_data[0][1]]

        avail_mm = LANDSCAPE_CONTENT_W_MM if self.in_landscape else PORTRAIT_CONTENT_W_MM
        total_dxa = int(round(avail_mm / 25.4 * 1440))

        is_func_table = (
            ncols == 6
            and "函数名" in header_texts
            and "所属文件" in header_texts
            and "实现思想" in header_texts
        )
        if is_func_table:
            # 横向 A4 显式黄金列宽：实现思想占 36%（≥35%），函数名与路径充足不拆碎
            ratios = [0.17, 0.16, 0.13, 0.09, 0.09, 0.36]
            col_widths = [int(total_dxa * r) for r in ratios]
            col_widths[-1] = total_dxa - sum(col_widths[:-1])
            font_sz = 9.0
        else:
            col_max_vis = [4] * ncols
            for _, cells in rows_data:
                for c_idx, cell_children in enumerate(cells):
                    plain = "".join(c.content for c in cell_children if c.content)
                    seg_max = max((visual_len(s) for s in re.split(r"<br\s*/?>|\n", plain)), default=4)
                    col_max_vis[c_idx] = max(col_max_vis[c_idx], min(seg_max, 42))

            min_col_dxa = max(620, int(total_dxa / (ncols * 2.2)))
            vis_sum = sum(col_max_vis) or ncols
            col_widths = [max(min_col_dxa, int(total_dxa * (v / vis_sum))) for v in col_max_vis]
            cur_sum = sum(col_widths)
            col_widths = [max(480, int(w * total_dxa / cur_sum)) for w in col_widths]
            col_widths[-1] = max(480, total_dxa - sum(col_widths[:-1]))
            font_sz = 9.5 if ncols <= 4 else (8.5 if ncols <= 6 else 7.8)

        line_sp = font_sz + 3.5

        table = self.doc.add_table(rows=nrows, cols=ncols)
        table.alignment = WD_TABLE_ALIGNMENT.CENTER

        for r_idx, (is_head, cells) in enumerate(rows_data):
            row = table.rows[r_idx]
            for c_idx in range(ncols):
                cell = row.cells[c_idx]
                cell.vertical_alignment = WD_ALIGN_VERTICAL.CENTER
                p = cell.paragraphs[0]
                p.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
                p.paragraph_format.line_spacing = Pt(line_sp)
                p.paragraph_format.space_before = Pt(1)
                p.paragraph_format.space_after = Pt(1)
                if c_idx < len(cells):
                    self._render_inline_tokens(
                        p,
                        cells[c_idx],
                        md_path,
                        base_size_pt=font_sz,
                        base_bold=(is_head or r_idx == 0),
                        break_identifiers=True,
                    )
            if is_head or r_idx == 0:
                mark_row_header(row, keep_with_next=(nrows > 1))
            else:
                mark_row_cant_split(row)

        set_table_borders_and_layout(table, total_dxa, col_widths)
        p_after = self.doc.add_paragraph()
        p_after.paragraph_format.space_before = Pt(0)
        p_after.paragraph_format.space_after = Pt(3)
        p_after.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
        p_after.paragraph_format.line_spacing = Pt(4)
        self.at_fresh_page = False
        self.last_text_para = None
        return i + 1

    def render_markdown_fragment(
        self,
        md_text: str,
        md_path: Path,
        *,
        heading_shift: int = 0,
        skip_first_h1: bool = False,
        rename_d13_h2: bool = False,
    ) -> None:
        """将任意 Markdown 文本片段渲染进当前 Word 文档位置。"""
        tokens = self.md.parse(md_text)
        skipped_h1 = False
        blockquote_depth = 0
        list_stack: list[tuple[str, int]] = []

        i = 0
        while i < len(tokens):
            tok = tokens[i]
            t = tok.type

            if t == "heading_open":
                level = int(tok.tag[1])
                inline_tok = tokens[i + 1]
                plain_title = "".join(c.content for c in (inline_tok.children or []) if c.content).strip()

                if skip_first_h1 and level == 1 and not skipped_h1:
                    skipped_h1 = True
                    i += 3
                    continue

                eff_level = min(4, max(1, level + heading_shift))
                h = self.doc.add_heading("", level=eff_level)
                sz = {1: 15.0, 2: 14.0, 3: 12.5, 4: 12.0}[eff_level]

                if rename_d13_h2 and level == 2:
                    m_sec = re.match(r"^13\.(\d+)\s+(.+)$", plain_title)
                    if m_sec:
                        r = h.add_run(f"13.4.{m_sec.group(1)} {m_sec.group(2)}")
                        set_run_font(r, size_pt=sz, bold=True)
                        self.at_fresh_page = False
                        self.last_text_para = h
                        i += 3
                        continue

                self._render_inline_tokens(h, inline_tok.children or [], md_path, base_size_pt=sz, base_bold=True)
                self.at_fresh_page = False
                self.last_text_para = h
                i += 3
                continue

            if t == "paragraph_open":
                inline_tok = tokens[i + 1]
                children = inline_tok.children or []

                non_empty = [c for c in children if not (c.type == "text" and not c.content.strip())]
                if len(non_empty) == 1 and non_empty[0].type == "image":
                    img_tok = non_empty[0]
                    src = img_tok.attrGet("src") or ""
                    alt = img_tok.content or Path(src).stem

                    explicit_cap: str | None = None
                    consume_next_para = False
                    if (
                        i + 5 < len(tokens)
                        and tokens[i + 3].type == "paragraph_open"
                        and tokens[i + 4].type == "inline"
                    ):
                        next_children = tokens[i + 4].children or []
                        next_plain = "".join(c.content for c in next_children if c.content).strip()
                        if (
                            next_children
                            and next_children[0].type == "em_open"
                            and next_children[-1].type == "em_close"
                            and re.match(r"^图\s*\d+-\d+", next_plain)
                        ):
                            explicit_cap = next_plain
                            consume_next_para = True

                    self._insert_figure(src, alt, md_path, explicit_caption=explicit_cap)
                    i += 6 if consume_next_para else 3
                    continue

                p = self.doc.add_paragraph()
                p.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
                p.paragraph_format.line_spacing = Pt(18.0)

                if blockquote_depth > 0:
                    p.paragraph_format.line_spacing = Pt(15.5)
                    p.paragraph_format.left_indent = Mm(6 * blockquote_depth)
                    p.paragraph_format.right_indent = Mm(4)
                    p.paragraph_format.space_before = Pt(2)
                    p.paragraph_format.space_after = Pt(3)
                    set_paragraph_shading_and_border(p, fill_hex="F8F9FA", border_hex="888888", left_only=True)
                    self._render_inline_tokens(p, children, md_path, base_size_pt=10.5)
                elif list_stack:
                    depth = len(list_stack)
                    kind, num = list_stack[-1]
                    p.paragraph_format.left_indent = Mm(7 * depth)
                    p.paragraph_format.first_line_indent = Mm(-4)
                    p.paragraph_format.space_before = Pt(0)
                    p.paragraph_format.space_after = Pt(3)
                    if num > 0:
                        prefix = "• " if kind == "bullet" else f"{num}. "
                        r_pre = p.add_run(prefix)
                        set_run_font(r_pre, size_pt=12.0, bold=(kind == "ordered"))
                        list_stack[-1] = (kind, -abs(num))
                    self._render_inline_tokens(p, children, md_path, base_size_pt=12.0)
                else:
                    p.paragraph_format.space_before = Pt(0)
                    p.paragraph_format.space_after = Pt(4)
                    self._render_inline_tokens(p, children, md_path, base_size_pt=12.0)

                self.at_fresh_page = False
                self.last_text_para = p
                i += 3
                continue

            if t in ("fence", "code_block"):
                self._render_code_block(tok.content)
                i += 1
                continue

            if t == "table_open":
                i = self._render_md_table(tokens, i, md_path)
                continue

            if t == "blockquote_open":
                blockquote_depth += 1
                i += 1
                continue

            if t == "blockquote_close":
                blockquote_depth = max(0, blockquote_depth - 1)
                i += 1
                continue

            if t == "bullet_list_open":
                list_stack.append(("bullet", 0))
                i += 1
                continue

            if t == "bullet_list_close":
                if list_stack:
                    list_stack.pop()
                i += 1
                continue

            if t == "ordered_list_open":
                start_num = int(tok.attrGet("start") or 1)
                list_stack.append(("ordered", start_num - 1))
                i += 1
                continue

            if t == "ordered_list_close":
                if list_stack:
                    list_stack.pop()
                i += 1
                continue

            if t == "list_item_open":
                if list_stack:
                    kind, num = list_stack[-1]
                    if kind == "bullet":
                        list_stack[-1] = ("bullet", 1)
                    else:
                        list_stack[-1] = ("ordered", abs(num) + 1)
                i += 1
                continue

            if t == "list_item_close":
                i += 1
                continue

            if t == "hr":
                p_hr = self.doc.add_paragraph()
                p_hr.paragraph_format.space_before = Pt(2)
                p_hr.paragraph_format.space_after = Pt(4)
                p_hr.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
                p_hr.paragraph_format.line_spacing = Pt(6)
                ppr = p_hr._p.get_or_add_pPr()
                pbdr = parse_xml(
                    f'<w:pBdr {nsdecls("w")}>'
                    f'  <w:bottom w:val="single" w:sz="4" w:space="1" w:color="CCCCCC"/>'
                    f'</w:pBdr>'
                )
                insert_ooxml_ordered(ppr, pbdr, PPR_ORDER)
                self.at_fresh_page = False
                self.last_text_para = None
                i += 1
                continue

            if t == "html_block":
                raw_html = tok.content.strip()
                if raw_html.startswith("<!--") and raw_html.endswith("-->"):
                    i += 1
                    continue
                raise RuntimeError(f"{md_path}: 不支持的块级 HTML 语法 -> {raw_html[:80]!r}")

            raise RuntimeError(f"{md_path}: 遇到未知块级 Markdown 语法 token -> {t!r}")

    def _read_src(self, rel: str) -> tuple[Path, str]:
        p = self.repo_root / rel
        if not p.is_file():
            raise RuntimeError(f"缺少报告源文件：{p}")
        return p, p.read_text(encoding="utf-8")

    def build_full_book(self) -> None:
        """严格按老师最新模板原词原序组装全书（9 大 H1 + 1 个末尾附录 H1）。"""
        self.add_cover_page()
        self.add_toc_page()

        # 1. 课程设计分工说明
        p01, t01 = self._read_src("docs/report/B/01-task.md")
        self.add_h1("课程设计分工说明")
        self.render_markdown_fragment(t01, p01, heading_shift=0, skip_first_h1=True)

        # 2. PL/0语言的语法图描述
        p02, t02 = self._read_src("docs/report/B/02-language.md")
        self.add_h1("PL/0语言的语法图描述")
        self.render_markdown_fragment(t02, p02, heading_shift=0, skip_first_h1=True)

        # 3. 系统设计（严格使用模板指定的 3 个 H2，小节按出现顺序连续编号为 3.1–3.6）
        p03, t03 = self._read_src("docs/report/B/03-design.md")
        part_arch, part_modules, part_flow = split_design_03_into_template_three(t03)
        self.add_h1("系统设计")
        self.add_h2("系统的总体结构")
        self.render_markdown_fragment(part_arch, p03, heading_shift=0)
        self.add_h2("主要功能模块的设计")
        self.render_markdown_fragment(part_modules, p03, heading_shift=0)
        self.add_h2("系统运行流程", page_break_before=True)
        self.render_markdown_fragment(part_flow, p03, heading_shift=0)

        # 4. 系统实现（11 个核心章节使用「第 4 章」–「第 14 章」作为 H2，彻底消除小节重号）
        self.add_h1("系统实现")
        impl_modules = [
            ("第 4 章　词法分析", "docs/report/A/04-lexer.md", "刘有康（A）"),
            ("第 5 章　语法分析", "docs/report/A/05-parser.md", "刘有康（A）"),
            ("第 6 章　语义分析与属性文法", "docs/report/B/06-semantic.md", "钱梓恒（B）"),
            ("第 7 章　中间代码生成与拉链回填", "docs/report/B/07-ir.md", "钱梓恒（B）"),
            ("第 8 章　代码优化", "docs/report/C/08-opt.md", "刘通良（C）"),
            ("第 9 章　正确性验证", "docs/report/C/09-verify.md", "刘通良（C）"),
            ("第 10 章　存储分配与目标代码生成", "docs/report/D/10-codegen.md", "金正扬（D）"),
            ("第 11 章　解释执行与多目标", "docs/report/D/11-vm.md", "金正扬（D）"),
            ("第 12 章　开发与演示工具", "docs/report/B/12-tools.md", "全组（钱梓恒统稿）"),
            ("第 13 章　全组测试与性能总览", "docs/report/B/13-test.md", "全组（钱梓恒统稿）"),
            ("第 14 章　语言与工具对比及文献综述", "docs/report/B/14-survey.md", "全组（钱梓恒统稿）"),
        ]
        for h2_title, rel, owner in impl_modules:
            p, txt = self._read_src(rel)
            head_preview = "\n".join(txt.splitlines()[:8])
            need_owner = "负责人" not in head_preview
            self.add_h2(h2_title, owner=(owner if need_owner else None))
            self.render_markdown_fragment(txt, p, heading_shift=1, skip_first_h1=True)

            # 将 D/13-test.md 并入 4.10 末作为 13.4 节，内部 13.1–13.4 动态重编号为 13.4.1–13.4.4
            if rel == "docs/report/B/13-test.md":
                pd13, td13 = self._read_src("docs/report/D/13-test.md")
                h3 = self.doc.add_heading("", level=3)
                r3 = h3.add_run("13.4 后端专项测试与性能补充（D 侧实测）")
                set_run_font(r3, size_pt=12.5, bold=True)
                self.last_text_para = h3
                self.render_markdown_fragment(td13, pd13, heading_shift=2, skip_first_h1=True, rename_d13_h2=True)

        # 读取第 16 章与第 15 章供模板第 5–10 大节切片组装
        p16, t16 = self._read_src("docs/report/B/16-appendix.md")
        p15, t15 = self._read_src("docs/report/B/15-summary.md")

        # 5. 系统主要函数说明（主要功能、输入\输出、实现思想）（横向 A4 分节）
        sec16_2 = strip_first_h2_line(extract_h2_section(t16, "16.2"))
        self.add_h1(r"系统主要函数说明（主要功能、输入\输出、实现思想）", landscape=True)
        # 原 ### 16.2.1 升为 H2（heading_shift = -1）
        self.render_markdown_fragment(sec16_2, p16, heading_shift=-1)

        # 6. 系统代码（必须有注释）（切回纵向 A4 分节）
        sec16_3 = strip_first_h2_line(extract_h2_section(t16, "16.3"))
        self.add_h1("系统代码（必须有注释）", landscape=False)
        self.render_markdown_fragment(sec16_3, p16, heading_shift=-1)

        # 7. 课程设计心得（从 B/15-summary.md 提取 15.1–15.4）
        self.add_h1("课程设计心得")
        summary_parts = [extract_h2_section(t15, pfx) for pfx in ("15.1", "15.2", "15.3", "15.4")]
        self.render_markdown_fragment("\n\n".join(summary_parts), p15, heading_shift=0)

        # 8. 建议和意见（从 B/15-summary.md 提取 15.5）
        self.add_h1("建议和意见")
        sec15_5 = strip_first_h2_line(extract_h2_section(t15, "15.5"))
        self.render_markdown_fragment(sec15_5, p15, heading_shift=-1)

        # 9. 参考资料（从 B/15-summary.md 提取 15.6）
        self.add_h1("参考资料")
        sec15_6 = strip_first_h2_line(extract_h2_section(t15, "15.6"))
        self.render_markdown_fragment(sec15_6, p15, heading_shift=-1)

        # 10. 附录：构建指南、用例清单与专题技术材料（16.1 + 16.4 + 8 份专题附录 A–H）
        self.add_h1("附录：构建指南、用例清单与专题技术材料")
        sec16_1 = strip_first_h2_line(extract_h2_section(t16, "16.1"))
        self.add_h2("附录 A　跨平台构建、测试与运行指南")
        self.render_markdown_fragment(sec16_1, p16, heading_shift=0)

        sec16_4 = strip_first_h2_line(extract_h2_section(t16, "16.4"))
        self.add_h2("附录 B　端到端测试用例分类汇总表")
        self.render_markdown_fragment(sec16_4, p16, heading_shift=0)

        topic_appendices = [
            ("专题附录 A　C− 词法、文法改写、规范事件与覆盖", "docs/report/A/06-cminus.md", "钱梓恒（代 A 推进）"),
            ("专题附录 B　PL/0 无损源码格式化器", "docs/report/A/07-formatter.md", "钱梓恒（代 A 推进）"),
            ("专题附录 C　PL/0 语言服务器与 VS Code 扩展", "docs/report/A/08-lsp.md", "钱梓恒（代 A 推进）"),
            ("专题附录 D　增量分析（Q7）与 Flex/Bison 对照前端（Q2）", "docs/report/A/09-incremental.md", "钱梓恒（代 A 推进）"),
            ("专题附录 E　多目标后端（WebAssembly 与 LLVM IR）", "docs/report/D/targets.md", "金正扬（D）"),
            ("专题附录 F　假想机与运行时可逆调试细节", "docs/report/D/vm.md", "金正扬（D）"),
            ("专题附录 G　VS Code 调试扩展与离线运行面板", "docs/report/D/debug.md", "金正扬（D）"),
            ("专题附录 H　D 后端与小组接口及联调规范", "docs/report/D/接口与联调.md", "金正扬（D）"),
        ]
        for title, rel, owner in topic_appendices:
            pt, tt = self._read_src(rel)
            head_preview = "\n".join(tt.splitlines()[:8])
            need_owner = "负责人" not in head_preview
            self.add_h2(title, owner=(owner if need_owner else None))
            self.render_markdown_fragment(tt, pt, heading_shift=1, skip_first_h1=True)

    def validate_rendered_document(self) -> None:
        """出版级质量门禁断言：校验标题节号唯一性、零裸 ** / $...$ / ../ / URL 百分号编码。"""
        errors: list[str] = []

        # 1. 标题编号唯一性检查
        seen_sec_nums: dict[str, list[str]] = {}
        for p in self.doc.paragraphs:
            if p.style and p.style.name.startswith("Heading"):
                txt = p.text.strip()
                m = re.match(r"^(\d+(?:\.\d+)+)\b", txt)
                if m:
                    seen_sec_nums.setdefault(m.group(1), []).append(f"{p.style.name}: {txt}")
        for num, items in sorted(seen_sec_nums.items()):
            if len(items) > 1:
                errors.append(f"[标题重号] 节号 {num} 重复出现：{items}")

        # 2. 正文段落与表格单元格裸标记检查（排除代码块与合法 glob 路径）
        w_ns = "{http://schemas.openxmlformats.org/wordprocessingml/2006/main}"

        def is_code_para(para) -> bool:
            ppr = para._p.find(f"{w_ns}pPr")
            if ppr is not None:
                shd = ppr.find(f"{w_ns}shd")
                if shd is not None and shd.attrib.get(f"{w_ns}fill") == "F6F8FA":
                    return True
            return False

        def check_plain_text(loc: str, raw_txt: str) -> None:
            txt = raw_txt.replace("\u200b", "")
            # 排除 tests/cases/** 等 glob 路径
            no_glob = re.sub(r"[A-Za-z0-9_./-]+/\*\*(?:/[A-Za-z0-9_.*-]+)?", "", txt)
            if "**" in no_glob:
                errors.append(f"[裸星号 **] {loc}: {txt[:120]}")
            if re.search(r"\$[^$\n]+\$", txt):
                errors.append(f"[裸 LaTeX $...$] {loc}: {txt[:120]}")
            if "../" in txt:
                errors.append(f"[裸相对路径 ../] {loc}: {txt[:120]}")
            if re.search(r"%[0-9A-Fa-f]{2}", txt):
                errors.append(f"[URL 百分号编码] {loc}: {txt[:120]}")

        for idx, p in enumerate(self.doc.paragraphs):
            if is_code_para(p):
                continue
            check_plain_text(f"P{idx}", p.text)

        for tidx, tbl in enumerate(self.doc.tables):
            for ridx, row in enumerate(tbl.rows):
                for cidx, cell in enumerate(row.cells):
                    for p in cell.paragraphs:
                        check_plain_text(f"T{tidx}R{ridx}C{cidx}", p.text)

        if errors:
            preview = "\n  ".join(errors[:25])
            raise RuntimeError(f"Word 出版级内置检查失败（共 {len(errors)} 处违例）：\n  {preview}")

    @staticmethod
    def validate_ooxml_order(document_xml: bytes) -> None:
        """严格校验生成的 word/document.xml 中全部 pPr/rPr/tblPr/tcPr 子元素均符合 OOXML Schema 顺序。"""
        w_ns = "{http://schemas.openxmlformats.org/wordprocessingml/2006/main}"
        orders = {
            "pPr": PPR_ORDER,
            "rPr": RPR_ORDER,
            "tblPr": TBLPR_ORDER,
            "tcPr": TCPR_ORDER,
        }
        root = ET.fromstring(document_xml)
        violations: list[str] = []
        for tag, order in orders.items():
            for el in root.iter(w_ns + tag):
                children = [c.tag.split("}")[-1] for c in el]
                ranks = [(order.index(ch), ch) for ch in children if ch in order]
                for a, b in zip(ranks, ranks[1:]):
                    if a[0] > b[0]:
                        violations.append(f"w:{tag} 顺序违规：{children}")
                        break
        if violations:
            preview = "\n  ".join(violations[:10])
            raise RuntimeError(f"OOXML Schema 元素顺序检查失败（共 {len(violations)} 处）：\n  {preview}")

    def save_deterministic(self, out_path: Path) -> str:
        """执行内置出版级断言并保存 .docx（规范化 ZIP 顺序与时间戳），返回 SHA-256 十六进制摘要。"""
        self.validate_rendered_document()
        out_path.parent.mkdir(parents=True, exist_ok=True)
        buf = io.BytesIO()
        self.doc.save(buf)
        buf.seek(0)

        out_buf = io.BytesIO()
        with zipfile.ZipFile(buf, "r") as zin, zipfile.ZipFile(
            out_buf, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9
        ) as zout:
            for name in sorted(zin.namelist()):
                data = zin.read(name)
                if name == "word/document.xml":
                    self.validate_ooxml_order(data)
                info = zipfile.ZipInfo(filename=name, date_time=FIXED_ZIP_TIME)
                info.compress_type = zipfile.ZIP_DEFLATED
                info.create_system = 3
                info.external_attr = 0o644 << 16
                zout.writestr(info, data)

        final_bytes = out_buf.getvalue()
        out_path.write_bytes(final_bytes)
        return hashlib.sha256(final_bytes).hexdigest()


def export_preview_pdf_via_word(docx_path: Path, pdf_path: Path, timeout_seconds: int = 300) -> None:
    """在独立临时副本中调用本机 Word COM 刷新目录页码并导出预览 PDF（限时 300s）。"""
    helper = (
        "import pathlib, pythoncom, shutil, sys, tempfile, win32com.client\n"
        "pythoncom.CoInitialize()\n"
        "src = pathlib.Path(sys.argv[1])\n"
        "pdf = pathlib.Path(sys.argv[2])\n"
        "with tempfile.TemporaryDirectory() as td:\n"
        "    tmp = pathlib.Path(td) / src.name\n"
        "    shutil.copy2(src, tmp)\n"
        "    word = win32com.client.DispatchEx('Word.Application')\n"
        "    word.Visible = False\n"
        "    word.DisplayAlerts = 0\n"
        "    try:\n"
        "        word.AutomationSecurity = 3\n"
        "    except Exception:\n"
        "        pass\n"
        "    try:\n"
        "        word.Options.ConfirmConversions = False\n"
        "    except Exception:\n"
        "        pass\n"
        "    doc = None\n"
        "    try:\n"
        "        doc = word.Documents.Open(str(tmp.resolve()), ConfirmConversions=False, ReadOnly=False, AddToRecentFiles=False, NoEncodingDialog=True)\n"
        "        for toc in doc.TablesOfContents:\n"
        "            toc.Update()\n"
        "        for sec in doc.Sections:\n"
        "            for ftr in (sec.Footers(1), sec.Headers(1)):\n"
        "                try:\n"
        "                    ftr.Range.Fields.Update()\n"
        "                except Exception:\n"
        "                    pass\n"
        "        pdf.parent.mkdir(parents=True, exist_ok=True)\n"
        "        doc.SaveAs2(str(pdf.resolve()), FileFormat=17)\n"
        "    finally:\n"
        "        if doc is not None:\n"
        "            doc.Close(False)\n"
        "        word.Quit()\n"
        "        pythoncom.CoUninitialize()\n"
    )
    proc = subprocess.Popen(
        [sys.executable, "-c", helper, str(docx_path.resolve()), str(pdf_path.resolve())],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    try:
        out, err = proc.communicate(timeout=timeout_seconds)
    except subprocess.TimeoutExpired:
        proc.kill()
        raise RuntimeError(f"Word COM 导出预览 PDF 超过 {timeout_seconds} 秒超时")
    if proc.returncode != 0 or not pdf_path.is_file():
        raise RuntimeError(f"Word COM 导出预览 PDF 失败（exit={proc.returncode}）：\n{out}\n{err}")


def load_cover_config(cover_path: str | None) -> dict[str, object]:
    cfg: dict[str, object] = dict(DEFAULT_COVER)
    if cover_path:
        p = Path(cover_path)
        if not p.is_file():
            raise RuntimeError(f"找不到封面配置文件：{p}")
        data = json.loads(p.read_text(encoding="utf-8"))
        if not isinstance(data, dict):
            raise RuntimeError("封面配置文件顶层必须为 JSON 对象")
        for k, v in data.items():
            if v is not None:
                cfg[str(k)] = v
    return cfg


def main(argv: list[str] | None = None) -> int:
    ensure_utf8_stdio()
    parser = argparse.ArgumentParser(description="按最新课程设计模板生成确定性 Word 总报告（.docx）")
    parser.add_argument("--out", required=True, help="输出目录（建议使用仓库外目录如 D:\\compiler-principle\\final-deliverables）")
    parser.add_argument("--cover", default=None, help="可选封面字段 JSON 配置文件路径")
    parser.add_argument("--final", action="store_true", help="终稿模式：启用全部完备性闸门校验")
    parser.add_argument("--preview-pdf", action="store_true", help="附加使用本机 Word COM 刷新目录并导出预览 PDF（限时 300s）")
    args = parser.parse_args(argv)

    repo_root = Path(__file__).resolve().parents[2]
    out_dir = Path(args.out).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    cache_dir = out_dir / "_svg_png_cache"

    cover = load_cover_config(args.cover)

    if args.final:
        issues = check_final_gates(repo_root, cover)
        if issues:
            print(f"[拒绝生成终稿] 检测到 {len(issues)} 项尚未完成或待确认条目：", file=sys.stderr)
            for idx, item in enumerate(issues, 1):
                print(f"  {idx:2d}. {item}", file=sys.stderr)
            return 1
        out_name = "PL0-Lens-编译原理课程设计总报告.docx"
    else:
        out_name = "PL0-Lens-编译原理课程设计总报告-草稿.docx"

    out_docx = out_dir / out_name
    builder = DocxReportBuilder(repo_root=repo_root, cache_dir=cache_dir, cover=cover)
    builder.build_full_book()

    sha256_hex = builder.save_deterministic(out_docx)
    print(f"[成功] 已生成 Word 总报告：{out_docx}")
    print(f"[SHA-256] {sha256_hex}")

    if args.preview_pdf:
        pdf_path = out_docx.with_suffix(".pdf")
        export_preview_pdf_via_word(out_docx, pdf_path, timeout_seconds=300)
        print(f"[成功] 已导出预览 PDF：{pdf_path}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
