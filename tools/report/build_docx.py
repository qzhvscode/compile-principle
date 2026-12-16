#!/usr/bin/env python3
"""确定性 Word 课程设计总报告生成脚本。

用法：
    python3 tools/report/build_docx.py --out <仓库外输出目录> [--cover cover.json] [--final] [--preview-pdf]

特性：
  1. 严格对齐课程设计报告模板规格：A4 纵向（上下 72pt、左右 90pt）、封面 36pt/16pt、
     正文 12pt / 行距 18pt / KaiTi_GB2312（回退楷体）、原生目录域 + 模板条目与 16 章对照表；
  2. 原样组装全组 16 章与 7 份附录专题材料（绝不修改 A/C/D 源文件，排除 README.md 与 evidence/），
     自动统一章标题格式并在每章首标注负责人；
  3. 基于 markdown-it-py 严格解析：缺失图片或未知语法直接报错；表格表头设跨页重复（w:tblHeader）
     并固定列宽防越界；代码块自动软折行不超页宽；站内链接转为纸面可读文字；
  4. SVG 通过本机 Inkscape 渲染为 300 dpi PNG（缓存于 --out 子目录，绝不写入仓库，禁用 cairosvg）；
     architecture.svg / runtime_flow.svg / fact_cfg.svg 自动置于横向 A4 分节页；
     电子版高密度整图自动替换为纸面查阅提示，不强塞窄页；
  5. 固定文档元数据与 ZIP 条目时间戳，连续运行两次产出的 .docx 逐字节 SHA-256 完全一致；
  6. --final 终稿闸门：若检测到「待本人填写」「待钱梓恒本人核改确认」、封面空白横线或未同步/未重测标记，
     立即列出全部阻断项并拒绝生成（退出码 1）。
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
from datetime import datetime
import hashlib
import io
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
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
# 全局版式与内容常量
# ============================================================================

FIXED_DT = datetime(2026, 12, 15, 0, 0, 0)
FIXED_ZIP_TIME = (2026, 12, 15, 0, 0, 0)

BODY_FONT_EAST_ASIA = "KaiTi_GB2312"
BODY_FONT_ASCII = "Times New Roman"
CODE_FONT_ASCII = "Consolas"
CODE_FONT_EAST_ASIA = "SimSun"

# A4 页面尺寸与模板边距（纵向：上下 72pt、左右 90pt）
A4_W_MM = 210.0
A4_H_MM = 297.0
PORTRAIT_TOP_PT = 72.0
PORTRAIT_BOTTOM_PT = 72.0
PORTRAIT_LEFT_PT = 90.0
PORTRAIT_RIGHT_PT = 90.0
# 纵向内容区宽度：210mm - 2*(90/72*25.4)mm = 146.5mm，留 1.5mm 安全裕量
PORTRAIT_CONTENT_W_MM = 145.0
PORTRAIT_MAX_IMG_H_MM = 190.0

# 横向分节页边距（留足空间展示宽图）
LANDSCAPE_TOP_PT = 54.0
LANDSCAPE_BOTTOM_PT = 54.0
LANDSCAPE_LEFT_PT = 64.0
LANDSCAPE_RIGHT_PT = 64.0
LANDSCAPE_CONTENT_W_MM = 250.0
LANDSCAPE_MAX_IMG_H_MM = 138.0

# 需要置于横向 A4 分节页的宽图
LANDSCAPE_FIGURES = {
    "architecture.svg",
    "runtime_flow.svg",
    "fact_cfg.svg",
}

# 仅供电子版放大查阅的高密度整图（不强塞进窄页）
ELECTRONIC_ONLY_FIGURES = {
    "overview.svg",
    "fact_parse_tree.svg",
    "fact_ast.svg",
    "fact_annotated_tree.svg",
    "fact_attribute_graph.svg",
}

# 默认封面字段（绝不猜测班级、指导老师、地点、时间与日期）
DEFAULT_COVER: dict[str, str] = {
    "title_top": "《编译原理》课程设计",
    "title_sub": "实验报告书",
    "project_name": "PL/0 Lens：可解释、可验证、可交互的 PL/0 编译系统",
    "class": "__________________________",
    "student_id": "162430329 / 162430311 / 162430313 / 162430310",
    "members": "刘有康（A，162430329）、钱梓恒（B，162430311）、刘通良（C，162430313）、金正扬（D，162430310）",
    "advisor": "__________________________",
    "location": "__________________________",
    "period": "__________________________",
    "date": "______ 年 ____ 月 ____ 日",
}


@dataclass(frozen=True)
class ChapterSpec:
    """全书章节组装规格。"""

    rel_path: str
    kind: str  # "chapter" | "chapter_merge" | "appendix_topic"
    chapter_no: int | None
    title_override: str | None
    owner: str


# 全书严格组装顺序（不改动 A/C/D 源文件，排除各目录 README.md 与 evidence/）
BOOK_PLAN: list[ChapterSpec] = [
    ChapterSpec("docs/report/B/01-task.md", "chapter", 1, None, "钱梓恒（B）"),
    ChapterSpec("docs/report/B/02-language.md", "chapter", 2, None, "钱梓恒（B）"),
    ChapterSpec("docs/report/B/03-design.md", "chapter", 3, None, "钱梓恒（B）"),
    ChapterSpec("docs/report/A/04-lexer.md", "chapter", 4, None, "刘有康（A）"),
    ChapterSpec("docs/report/A/05-parser.md", "chapter", 5, None, "刘有康（A）"),
    ChapterSpec("docs/report/B/06-semantic.md", "chapter", 6, None, "钱梓恒（B）"),
    ChapterSpec("docs/report/B/07-ir.md", "chapter", 7, None, "钱梓恒（B）"),
    ChapterSpec("docs/report/C/08-opt.md", "chapter", 8, None, "刘通良（C）"),
    ChapterSpec("docs/report/C/09-verify.md", "chapter", 9, None, "刘通良（C）"),
    ChapterSpec("docs/report/D/10-codegen.md", "chapter", 10, None, "金正扬（D）"),
    ChapterSpec("docs/report/D/11-vm.md", "chapter", 11, None, "金正扬（D）"),
    ChapterSpec("docs/report/B/12-tools.md", "chapter", 12, None, "全组（钱梓恒统稿）"),
    ChapterSpec("docs/report/B/13-test.md", "chapter", 13, None, "全组（钱梓恒统稿）"),
    ChapterSpec("docs/report/D/13-test.md", "chapter_merge", 13, "13.4 后端专项测试与性能补充（D 侧实测）", "金正扬（D）"),
    ChapterSpec("docs/report/B/14-survey.md", "chapter", 14, None, "全组（钱梓恒统稿）"),
    ChapterSpec("docs/report/B/15-summary.md", "chapter", 15, None, "全组（各成员亲自填写心得）"),
    ChapterSpec("docs/report/B/16-appendix.md", "chapter", 16, None, "全组（钱梓恒统稿）"),
    # 附录专题材料
    ChapterSpec("docs/report/A/06-cminus.md", "appendix_topic", None, "专题附录 A　C− 词法、文法改写、规范事件与覆盖", "钱梓恒（代 A 推进）"),
    ChapterSpec("docs/report/A/07-formatter.md", "appendix_topic", None, "专题附录 B　PL/0 无损源码格式化器", "钱梓恒（代 A 推进）"),
    ChapterSpec("docs/report/A/08-lsp.md", "appendix_topic", None, "专题附录 C　PL/0 语言服务器与 VS Code 扩展", "钱梓恒（代 A 推进）"),
    ChapterSpec("docs/report/A/09-incremental.md", "appendix_topic", None, "专题附录 D　增量分析（Q7）与 Flex/Bison 对照前端（Q2）", "钱梓恒（代 A 推进）"),
    ChapterSpec("docs/report/D/targets.md", "appendix_topic", None, "专题附录 E　多目标后端（WebAssembly 与 LLVM IR）", "金正扬（D）"),
    ChapterSpec("docs/report/D/vm.md", "appendix_topic", None, "专题附录 F　假想机与运行时可逆调试细节", "金正扬（D）"),
    ChapterSpec("docs/report/D/debug.md", "appendix_topic", None, "专题附录 G　VS Code 调试扩展与离线运行面板", "金正扬（D）"),
]


# ============================================================================
# XML 与字体/段落/表格底层工具
# ============================================================================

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
        rpr.insert(0, rfonts)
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
        rpr.insert(0, rfonts)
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
    """为代码块或引用框设置底纹与边框。"""
    ppr = para._p.get_or_add_pPr()
    shd = parse_xml(f'<w:shd {nsdecls("w")} w:val="clear" w:color="auto" w:fill="{fill_hex}"/>')
    ppr.append(shd)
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
    ppr.append(pbdr)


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
    """配置标准纵向或横向 A4 页面尺寸与边距。"""
    if landscape:
        section.orientation = WD_ORIENT.LANDSCAPE
        section.page_width = Mm(A4_H_MM)
        section.page_height = Mm(A4_W_MM)
        section.top_margin = Pt(LANDSCAPE_TOP_PT)
        section.bottom_margin = Pt(LANDSCAPE_BOTTOM_PT)
        section.left_margin = Pt(LANDSCAPE_LEFT_PT)
        section.right_margin = Pt(LANDSCAPE_RIGHT_PT)
    else:
        section.orientation = WD_ORIENT.PORTRAIT
        section.page_width = Mm(A4_W_MM)
        section.page_height = Mm(A4_H_MM)
        section.top_margin = Pt(PORTRAIT_TOP_PT)
        section.bottom_margin = Pt(PORTRAIT_BOTTOM_PT)
        section.left_margin = Pt(PORTRAIT_LEFT_PT)
        section.right_margin = Pt(PORTRAIT_RIGHT_PT)


def add_page_number_footer(section) -> None:
    """在页脚居中插入原生页码域（第 X 页 / 共 Y 页）。"""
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
    """为表格设置细黑实线边框、固定列宽与单元格内边距，防止超出页宽。"""
    tbl_pr = table._tbl.tblPr
    # 固定宽度与固定布局
    for tag in ("w:tblW", "w:tblLayout", "w:tblBorders", "w:tblCellMar"):
        for old in tbl_pr.findall(qn(tag)):
            tbl_pr.remove(old)

    tbl_w = OxmlElement("w:tblW")
    tbl_w.set(qn("w:w"), str(total_width_dxa))
    tbl_w.set(qn("w:type"), "dxa")
    tbl_pr.append(tbl_w)

    tbl_layout = OxmlElement("w:tblLayout")
    tbl_layout.set(qn("w:type"), "fixed")
    tbl_pr.append(tbl_layout)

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
    tbl_pr.append(borders)

    cell_mar = parse_xml(
        f'<w:tblCellMar {nsdecls("w")}>'
        f'  <w:top w:w="50" w:type="dxa"/>'
        f'  <w:left w:w="75" w:type="dxa"/>'
        f'  <w:bottom w:w="50" w:type="dxa"/>'
        f'  <w:right w:w="75" w:type="dxa"/>'
        f'</w:tblCellMar>'
    )
    tbl_pr.append(cell_mar)

    # 设置 tblGrid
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
            for old in tc_pr.findall(qn("w:tcW")):
                tc_pr.remove(old)
            tc_w = OxmlElement("w:tcW")
            tc_w.set(qn("w:w"), str(col_widths_dxa[idx]))
            tc_w.set(qn("w:type"), "dxa")
            tc_pr.append(tc_w)


def mark_row_header(row) -> None:
    """设置表头跨页重复（w:tblHeader）并添加浅灰底纹。"""
    tr_pr = row._tr.get_or_add_trPr()
    tr_pr.append(OxmlElement("w:tblHeader"))
    tr_pr.append(OxmlElement("w:cantSplit"))
    for cell in row.cells:
        tc_pr = cell._tc.get_or_add_tcPr()
        tc_pr.append(parse_xml(f'<w:shd {nsdecls("w")} w:val="clear" w:color="auto" w:fill="EAECEF"/>'))


def mark_row_cant_split(row) -> None:
    """禁止单个表格行跨页劈裂。"""
    tr_pr = row._tr.get_or_add_trPr()
    tr_pr.append(OxmlElement("w:cantSplit"))


def visual_len(text: str) -> int:
    """估算字符串视觉等宽列数（非 ASCII 字符按 2 列计）。"""
    return sum(2 if ord(ch) > 127 else 1 for ch in text)


def soft_wrap_code_line(line: str, max_cols: int = 78) -> list[str]:
    """将超长代码行按视觉列宽软折行，防止在 Word 中溢出页宽。"""
    expanded = line.replace("\t", "    ")
    if visual_len(expanded) <= max_cols:
        return [expanded]
    out: list[str] = []
    cur: list[str] = []
    width = 0
    for ch in expanded:
        cw = 2 if ord(ch) > 127 else 1
        if width + cw > max_cols and cur:
            out.append("".join(cur))
            cur = ["  ", ch]
            width = 2 + cw
        else:
            cur.append(ch)
            width += cw
    if cur:
        out.append("".join(cur))
    return out


# ============================================================================
# SVG 转 300 dpi PNG（优先 Inkscape，严禁使用 cairosvg）
# ============================================================================

def find_inkscape() -> str | None:
    """定位本机 Inkscape 可执行文件。"""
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
    """无 Inkscape 时的回退浏览器路径（仅作兜底，绝不用 cairosvg）。"""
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
        # 读取 SVG viewBox 尺寸按 3x 缩放截屏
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

    # 验证 PNG 有效且非空白
    with Image.open(png_path) as im:
        if im.width <= 0 or im.height <= 0:
            raise RuntimeError(f"生成的 PNG 尺寸异常：{png_path}")
    return png_path


# ============================================================================
# --final 终稿闸门检查
# ============================================================================

def check_final_gates(repo_root: Path, cover: dict[str, str]) -> list[str]:
    """扫描终稿阻断条件，返回未解决项列表。"""
    issues: list[str] = []

    # 1. 检查封面空白横线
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

    # 2. 扫描全书全部输入 Markdown 文件
    blocked_markers = (
        ("待本人填写", "成员心得占位未填写"),
        ("待钱梓恒本人核改确认", "钱梓恒心得尚未本人确认"),
        ("SYNC_AFTER_U1", "含待 U1 合并后同步的最新实测注记"),
        ("待后续主干模块状态修正合入后同步", "含待同步的 pl0 doctor 输出标记"),
    )
    for spec in BOOK_PLAN:
        p = repo_root / spec.rel_path
        if not p.is_file():
            issues.append(f"缺少章节源文件：{spec.rel_path}")
            continue
        text = p.read_text(encoding="utf-8")
        for lineno, line in enumerate(text.splitlines(), 1):
            for marker, reason in blocked_markers:
                if marker in line:
                    issues.append(f"{spec.rel_path}:{lineno} — {reason}（命中「{marker}」）")
    return issues


# ============================================================================
# 全书组装与 Markdown -> Word 渲染器
# ============================================================================

def normalize_chapter_heading(text: str) -> str:
    """统一章标题格式：如「第8章　代码优化」或「第 6 章 语义分析」→「第 8 章　代码优化」。"""
    m = re.match(r"^第\s*(\d+)\s*章[\s\u3000]+(.+)$", text.strip())
    if m:
        return f"第 {int(m.group(1))} 章\u3000{m.group(2).strip()}"
    return text.strip()


def resolve_link_display(href: str, md_path: Path, repo_root: Path) -> str:
    """将 Markdown 链接转换为纸面可读文本。"""
    href = href.strip()
    if href.startswith("http://") or href.startswith("https://"):
        return href
    if href.startswith("#"):
        return f"本节 {href}"
    target_no_anchor = href.split("#", 1)[0]
    if not target_no_anchor:
        return href
    resolved = (md_path.parent / target_no_anchor).resolve()
    try:
        rel = resolved.relative_to(repo_root).as_posix()
        return f"仓库 {rel}"
    except ValueError:
        return href


class DocxReportBuilder:
    """将全组 Markdown 报告渲染为规范 Word 文档。"""

    def __init__(self, repo_root: Path, cache_dir: Path, cover: dict[str, str]) -> None:
        self.repo_root = repo_root
        self.cache_dir = cache_dir
        self.cover = cover
        self.doc = Document()
        self.md = MarkdownIt("commonmark").enable("table").enable("strikethrough")
        self.fig_counter_by_chap: dict[int, int] = {}
        self.fig_global_counter = 0
        self.current_chapter_no: int | None = None
        self.in_landscape = False

        self._setup_base_document()

    def _setup_base_document(self) -> None:
        # 固定文档元数据（保证逐字节确定性）
        cp = self.doc.core_properties
        cp.author = "PL/0 Lens 课程设计小组"
        cp.title = f"{self.cover['title_top']} {self.cover['title_sub']}"
        cp.subject = self.cover["project_name"]
        cp.last_modified_by = "PL/0 Lens build_docx.py"
        cp.created = FIXED_DT
        cp.modified = FIXED_DT
        cp.revision = 1

        enable_update_fields_on_open(self.doc)

        sec = self.doc.sections[0]
        apply_section_page_setup(sec, landscape=False)
        sec.different_first_page_header_footer = True
        add_page_number_footer(sec)

        # 配置默认样式
        normal = self.doc.styles["Normal"]
        configure_style_font(normal, BODY_FONT_EAST_ASIA, BODY_FONT_ASCII, 12.0, bold=False)
        normal.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
        normal.paragraph_format.line_spacing = Pt(18.0)
        normal.paragraph_format.space_before = Pt(0)
        normal.paragraph_format.space_after = Pt(4)

        heading_specs = [
            ("Heading 1", 16.0, 14.0, 8.0),
            ("Heading 2", 14.0, 10.0, 6.0),
            ("Heading 3", 12.5, 8.0, 4.0),
            ("Heading 4", 12.0, 6.0, 3.0),
        ]
        for style_name, sz, sb, sa in heading_specs:
            st = self.doc.styles[style_name]
            configure_style_font(st, BODY_FONT_EAST_ASIA, BODY_FONT_ASCII, sz, bold=True)
            st.font.color.rgb = RGBColor(0x11, 0x11, 0x11)
            st.paragraph_format.space_before = Pt(sb)
            st.paragraph_format.space_after = Pt(sa)
            st.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
            st.paragraph_format.line_spacing = Pt(max(18.0, sz * 1.35))
            st.paragraph_format.keep_with_next = True

    def add_cover_page(self) -> None:
        """按课程设计模板实测规格生成封面（36pt 标题 + 16pt 字段）。"""
        for _ in range(2):
            p_sp = self.doc.add_paragraph()
            p_sp.paragraph_format.space_after = Pt(12)

        for line in (self.cover["title_top"], self.cover["title_sub"]):
            p = self.doc.add_paragraph()
            p.alignment = WD_ALIGN_PARAGRAPH.CENTER
            p.paragraph_format.line_spacing_rule = WD_LINE_SPACING.SINGLE
            p.paragraph_format.space_before = Pt(6)
            p.paragraph_format.space_after = Pt(10)
            r = p.add_run(line)
            set_run_font(r, size_pt=36.0, bold=True)

        p_proj = self.doc.add_paragraph()
        p_proj.alignment = WD_ALIGN_PARAGRAPH.CENTER
        p_proj.paragraph_format.space_before = Pt(8)
        p_proj.paragraph_format.space_after = Pt(28)
        r_proj = p_proj.add_run(self.cover["project_name"])
        set_run_font(r_proj, size_pt=16.0, bold=True, color_rgb=(0x22, 0x22, 0x22))

        fields = [
            ("班    级：", self.cover["class"]),
            ("学    号：", self.cover["student_id"]),
            ("小组成员：", self.cover["members"]),
            ("指导老师：", self.cover["advisor"]),
            ("课设地点：", self.cover["location"]),
            ("课设时间：", self.cover["period"]),
        ]
        for label, value in fields:
            p = self.doc.add_paragraph()
            p.alignment = WD_ALIGN_PARAGRAPH.LEFT
            p.paragraph_format.left_indent = Mm(10)
            p.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
            p.paragraph_format.line_spacing = Pt(28)
            p.paragraph_format.space_after = Pt(4)
            r_lbl = p.add_run(label)
            set_run_font(r_lbl, size_pt=16.0, bold=True)
            r_val = p.add_run(value)
            set_run_font(r_val, size_pt=14.0 if label == "小组成员：" else 16.0)

        for _ in range(3):
            p_sp = self.doc.add_paragraph()
            p_sp.paragraph_format.space_after = Pt(10)

        p_date = self.doc.add_paragraph()
        p_date.alignment = WD_ALIGN_PARAGRAPH.CENTER
        p_date.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
        p_date.paragraph_format.line_spacing = Pt(24)
        r_date = p_date.add_run(self.cover["date"])
        set_run_font(r_date, size_pt=16.0)

        self.doc.add_page_break()

    def add_toc_and_mapping_page(self) -> None:
        """生成 Word 原生目录域与紧随其后的「模板条目与 16 章对照表」。"""
        p_title = self.doc.add_paragraph()
        p_title.alignment = WD_ALIGN_PARAGRAPH.CENTER
        p_title.paragraph_format.space_before = Pt(6)
        p_title.paragraph_format.space_after = Pt(12)
        r_t = p_title.add_run("目\u3000\u3000录")
        set_run_font(r_t, size_pt=18.0, bold=True)

        p_toc = self.doc.add_paragraph()
        p_toc.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
        p_toc.paragraph_format.line_spacing = Pt(18.0)
        add_field(
            p_toc,
            'TOC \\o "1-3" \\h \\z \\u',
            "（请在 Microsoft Word 中右键单击此处选择「更新域」以自动填充全部章节页码）",
        )

        p_map_h = self.doc.add_paragraph()
        p_map_h.paragraph_format.space_before = Pt(16)
        p_map_h.paragraph_format.space_after = Pt(6)
        p_map_h.paragraph_format.keep_with_next = True
        r_mh = p_map_h.add_run("模板条目与本报告 16 章对照表")
        set_run_font(r_mh, size_pt=14.0, bold=True)

        mapping_rows = [
            ["课程设计报告模板条目", "本报告对应章节", "负责人与核心交付内容"],
            ["课程设计任务", "第 1 章", "钱梓恒（B）：总目标、C01–C25 合规矩阵、四人分工与贡献表、边界声明"],
            ["TINY 语言的语法图描述（本组实现 PL/0 及 C−）", "第 2 章（专题附录 A）", "钱梓恒（B）：严格 PL/0 EBNF、程序生成语法图、种别码表、运行语义与 C− 概览"],
            ["系统设计（总体结构、主要功能模块、运行流程）", "第 3 章", "钱梓恒（B）：总体架构图、规范事件流、模块契约、溯源 DAG 与运行流程图"],
            ["系统实现：词法分析与语法分析", "第 4–5 章（专题附录 D）", "刘有康（A）：手写/生成 DFA 等价判定、四套解析引擎对拍、错误修复与增量/Flex 对照"],
            ["系统实现：语义分析、符号表与中间代码", "第 6–7 章", "钱梓恒（B）：分层符号表与 xref、属性文法依赖图、四元式、双路回填与 C− 扩展翻译"],
            ["系统实现：代码优化与正确性验证", "第 8–9 章", "刘通良（C）：DAG 局部优化、活跃变量、自然循环外提、强度削弱/归纳变量与三方差分"],
            ["系统实现：目标代码与虚拟机执行", "第 10–11 章（专题附录 E–F）", "金正扬（D）：活动记录布局、P-code 生成、栈式 VM 可逆调试、Wasm 与 LLVM IR"],
            ["系统实现：开发工具、测试性能与语言对比", "第 12–14 章（专题附录 B、C、G）", "全组：CLI/自测/核对/格式化/LSP/DAP/web、全组测试矩阵、缺陷闭环、多工具对比与文献综述"],
            ["课程设计心得、建议和意见、参考资料", "第 15 章", "全组：四位成员各自心得、课程建议与大纲教材/21 篇经典前沿参考文献"],
            ["系统主要函数说明、带注释代码与用例清单", "第 16 章", "全组：三平台构建指南、52 个经脚本核验的核心函数表、8 段带注释关键源码与 207 例汇总"],
        ]
        self._render_simple_table(mapping_rows)

    def _render_simple_table(self, rows: list[list[str]]) -> None:
        """渲染纯文本辅助表格（如模板对照表）。"""
        nrows = len(rows)
        ncols = len(rows[0])
        table = self.doc.add_table(rows=nrows, cols=ncols)
        table.alignment = WD_TABLE_ALIGNMENT.CENTER

        avail_mm = LANDSCAPE_CONTENT_W_MM if self.in_landscape else PORTRAIT_CONTENT_W_MM
        total_dxa = int(round(avail_mm / 25.4 * 1440))
        weights = [0.28, 0.22, 0.50] if ncols == 3 else [1.0 / ncols] * ncols
        col_widths = [int(total_dxa * w) for w in weights]
        col_widths[-1] = total_dxa - sum(col_widths[:-1])

        for r_idx, row_data in enumerate(rows):
            row = table.rows[r_idx]
            if r_idx == 0:
                mark_row_header(row)
            else:
                mark_row_cant_split(row)
            for c_idx, txt in enumerate(row_data):
                cell = row.cells[c_idx]
                cell.vertical_alignment = WD_ALIGN_VERTICAL.CENTER
                p = cell.paragraphs[0]
                p.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
                p.paragraph_format.line_spacing = Pt(14.0)
                p.paragraph_format.space_before = Pt(1)
                p.paragraph_format.space_after = Pt(1)
                r = p.add_run(txt)
                set_run_font(r, size_pt=9.5, bold=(r_idx == 0))
        set_table_borders_and_layout(table, total_dxa, col_widths)

    def _switch_orientation(self, landscape: bool) -> None:
        """按需切换纵向/横向 A4 分节。"""
        if self.in_landscape == landscape:
            return
        sec = self.doc.add_section(WD_SECTION.NEW_PAGE)
        apply_section_page_setup(sec, landscape=landscape)
        sec.different_first_page_header_footer = False
        add_page_number_footer(sec)
        self.in_landscape = landscape

    def _next_figure_label(self) -> str:
        """生成确定性图表编号（按章编号，专题附录按全文续编）。"""
        self.fig_global_counter += 1
        if self.current_chapter_no is not None:
            cnt = self.fig_counter_by_chap.get(self.current_chapter_no, 0) + 1
            self.fig_counter_by_chap[self.current_chapter_no] = cnt
            return f"图 {self.current_chapter_no}-{cnt}"
        return f"图 A-{self.fig_global_counter}"

    def _render_inline_tokens(
        self,
        para,
        children: list[Token],
        md_path: Path,
        *,
        base_size_pt: float = 12.0,
        base_bold: bool = False,
        base_italic: bool = False,
    ) -> None:
        """将 markdown-it 行内 token 序列渲染为 Word Runs。"""
        bold = base_bold
        italic = base_italic
        strike = False
        link_stack: list[tuple[str, list[str]]] = []

        for tok in children:
            t = tok.type
            if t == "text":
                txt = tok.content
                if link_stack:
                    link_stack[-1][1].append(txt)
                r = para.add_run(txt)
                set_run_font(r, size_pt=base_size_pt, bold=bold, italic=italic)
                if strike:
                    r.font.strike = True
            elif t == "code_inline":
                txt = tok.content
                if link_stack:
                    link_stack[-1][1].append(txt)
                r = para.add_run(txt)
                set_run_font(
                    r,
                    east_asia=CODE_FONT_EAST_ASIA,
                    ascii_font=CODE_FONT_ASCII,
                    size_pt=max(8.0, base_size_pt - 1.5),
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
                # 中文段落内部 Markdown 软换行直接拼接（或英文单词间补空格）
                r = para.add_run("")
                set_run_font(r, size_pt=base_size_pt)
            elif t == "hardbreak":
                para.add_run().add_break()
            elif t == "link_open":
                href = tok.attrGet("href") or ""
                link_stack.append((href, []))
            elif t == "link_close":
                href, label_parts = link_stack.pop()
                label = "".join(label_parts).strip()
                target_note = resolve_link_display(href, md_path, self.repo_root)
                if target_note and target_note != label and target_note not in label:
                    r = para.add_run(f"（见 {target_note}）")
                    set_run_font(r, size_pt=max(8.0, base_size_pt - 1.0), color_rgb=(0x55, 0x55, 0x55))
            elif t == "html_inline":
                raw = tok.content.strip()
                if re.fullmatch(r"<br\s*/?>", raw, re.I):
                    para.add_run().add_break()
                elif raw.startswith("<!--") and raw.endswith("-->"):
                    continue
                else:
                    raise RuntimeError(f"{md_path}: 不支持的内联 HTML 语法 -> {raw!r}")
            elif t == "image":
                # 独立图片段已在上层截获；此处仅处理行内嵌图
                src = tok.attrGet("src") or ""
                alt = tok.content or Path(src).stem
                self._insert_figure(src, alt, md_path, explicit_caption=None)
            else:
                raise RuntimeError(f"{md_path}: 遇到未知行内 Markdown 语法 token -> {t!r}")

    def _insert_figure(
        self,
        src: str,
        alt: str,
        md_path: Path,
        explicit_caption: str | None = None,
    ) -> None:
        """插入图片（SVG 经 Inkscape 转 300 dpi PNG；宽图自动切横向分节）。"""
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
            return

        need_landscape = fname in LANDSCAPE_FIGURES
        if need_landscape:
            self._switch_orientation(True)

        if img_path.suffix.lower() == ".svg":
            raster_path = render_svg_to_png(img_path, self.cache_dir)
        else:
            raster_path = img_path

        with Image.open(raster_path) as im:
            px_w, px_h = im.size
        max_w_mm = LANDSCAPE_CONTENT_W_MM if self.in_landscape else PORTRAIT_CONTENT_W_MM
        max_h_mm = LANDSCAPE_MAX_IMG_H_MM if self.in_landscape else PORTRAIT_MAX_IMG_H_MM

        # 按 300 dpi 原始物理宽度与页面可用边界等比缩放，既不撑破页宽也不强拉模糊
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

        # 图注
        p_cap = self.doc.add_paragraph()
        p_cap.alignment = WD_ALIGN_PARAGRAPH.CENTER
        p_cap.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
        p_cap.paragraph_format.line_spacing = Pt(15.0)
        p_cap.paragraph_format.space_before = Pt(0)
        p_cap.paragraph_format.space_after = Pt(8)
        if explicit_caption:
            cap_text = explicit_caption
        else:
            fig_lbl = self._next_figure_label()
            cap_text = f"{fig_lbl}　{alt}"
        r_cap = p_cap.add_run(cap_text)
        set_run_font(r_cap, size_pt=10.5, bold=False, color_rgb=(0x33, 0x33, 0x33))

        if need_landscape:
            self._switch_orientation(False)

    def _render_code_block(self, code_text: str) -> None:
        """渲染代码块（等宽字体、自动软折行防超页宽、灰底细框）。"""
        max_cols = 132 if self.in_landscape else 78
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

    def _render_md_table(self, tokens: list[Token], start: int, md_path: Path) -> int:
        """解析并渲染 Markdown 表格，返回 table_close 之后的索引。"""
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
                # 下一个 token 为 inline
                if i + 1 < len(tokens) and tokens[i + 1].type == "inline":
                    cur_row.append(tokens[i + 1].children or [])
                    i += 1
                else:
                    cur_row.append([])
            i += 1

        if not rows_data:
            return i + 1

        ncols = max(len(r[1]) for r in rows_data)
        nrows = len(rows_data)

        # 按列最大视觉长度计算合理列宽比例
        col_max_vis = [4] * ncols
        for _, cells in rows_data:
            for c_idx, cell_children in enumerate(cells):
                plain = "".join(c.content for c in cell_children if c.content)
                # 折行单元格按最长分段计宽
                seg_max = max((visual_len(s) for s in re.split(r"<br\s*/?>|\n", plain)), default=4)
                col_max_vis[c_idx] = max(col_max_vis[c_idx], min(seg_max, 42))

        avail_mm = LANDSCAPE_CONTENT_W_MM if self.in_landscape else PORTRAIT_CONTENT_W_MM
        total_dxa = int(round(avail_mm / 25.4 * 1440))
        min_col_dxa = max(620, int(total_dxa / (ncols * 2.2)))
        vis_sum = sum(col_max_vis) or ncols
        col_widths: list[int] = []
        for v in col_max_vis:
            w = max(min_col_dxa, int(total_dxa * (v / vis_sum)))
            col_widths.append(w)
        # 归一化总宽精确等于 total_dxa
        cur_sum = sum(col_widths)
        col_widths = [max(480, int(w * total_dxa / cur_sum)) for w in col_widths]
        col_widths[-1] = max(480, total_dxa - sum(col_widths[:-1]))

        font_sz = 9.5 if ncols <= 4 else (8.5 if ncols <= 6 else 7.8)
        line_sp = font_sz + 3.5

        table = self.doc.add_table(rows=nrows, cols=ncols)
        table.alignment = WD_TABLE_ALIGNMENT.CENTER

        for r_idx, (is_head, cells) in enumerate(rows_data):
            row = table.rows[r_idx]
            if is_head or r_idx == 0:
                mark_row_header(row)
            else:
                mark_row_cant_split(row)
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
                    )

        set_table_borders_and_layout(table, total_dxa, col_widths)
        # 表后留小间距
        p_after = self.doc.add_paragraph()
        p_after.paragraph_format.space_before = Pt(0)
        p_after.paragraph_format.space_after = Pt(3)
        p_after.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
        p_after.paragraph_format.line_spacing = Pt(4)
        return i + 1

    def render_chapter(self, spec: ChapterSpec) -> None:
        """解析并渲染单个章节或专题附录 Markdown 文件。"""
        md_path = self.repo_root / spec.rel_path
        if not md_path.is_file():
            raise RuntimeError(f"章节文件不存在：{md_path}")

        self.current_chapter_no = spec.chapter_no
        if self.in_landscape:
            self._switch_orientation(False)

        # 每章（除并入第 13 章末的 D/13-test.md）从新页开始
        if spec.kind in ("chapter", "appendix_topic"):
            self.doc.add_page_break()

        raw_text = md_path.read_text(encoding="utf-8")
        tokens = self.md.parse(raw_text)

        # 判断原文前几行是否已含「负责人」说明；没有则自动补一行负责人标注
        head_preview = "\n".join(raw_text.splitlines()[:8])
        has_owner_line = "负责人" in head_preview

        heading_shift = 1 if spec.kind == "chapter_merge" else 0
        first_h1_seen = False

        blockquote_depth = 0
        list_stack: list[tuple[str, int]] = []  # ("bullet"|"ordered", counter)

        i = 0
        while i < len(tokens):
            tok = tokens[i]
            t = tok.type

            if t == "heading_open":
                level = int(tok.tag[1])
                inline_tok = tokens[i + 1]
                plain_title = "".join(c.content for c in (inline_tok.children or []) if c.content).strip()

                if level == 1 and not first_h1_seen:
                    first_h1_seen = True
                    if spec.title_override:
                        display_title = spec.title_override
                    else:
                        display_title = normalize_chapter_heading(plain_title)
                    eff_level = min(4, max(1, level + heading_shift))
                    h = self.doc.add_heading("", level=eff_level)
                    r = h.add_run(display_title)
                    sz = {1: 16.0, 2: 14.0, 3: 12.5, 4: 12.0}[eff_level]
                    set_run_font(r, size_pt=sz, bold=True)

                    if not has_owner_line:
                        p_own = self.doc.add_paragraph()
                        p_own.paragraph_format.space_before = Pt(0)
                        p_own.paragraph_format.space_after = Pt(6)
                        r_own = p_own.add_run(f"负责人：{spec.owner}")
                        set_run_font(r_own, size_pt=10.5, bold=True, color_rgb=(0x44, 0x44, 0x44))
                else:
                    eff_level = min(4, max(1, level + heading_shift))
                    h = self.doc.add_heading("", level=eff_level)
                    sz = {1: 16.0, 2: 14.0, 3: 12.5, 4: 12.0}[eff_level]
                    self._render_inline_tokens(h, inline_tok.children or [], md_path, base_size_pt=sz, base_bold=True)
                i += 3  # heading_open, inline, heading_close
                continue

            if t == "paragraph_open":
                inline_tok = tokens[i + 1]
                children = inline_tok.children or []

                # 检测独立图片段（单个 image token）
                non_empty = [c for c in children if not (c.type == "text" and not c.content.strip())]
                if len(non_empty) == 1 and non_empty[0].type == "image":
                    img_tok = non_empty[0]
                    src = img_tok.attrGet("src") or ""
                    alt = img_tok.content or Path(src).stem

                    # 检查紧随其后的段落是否为独立斜体图注（如 *图 6-1 ...*）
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
                    p.paragraph_format.left_indent = Mm(6 * blockquote_depth)
                    p.paragraph_format.right_indent = Mm(4)
                    p.paragraph_format.space_before = Pt(3)
                    p.paragraph_format.space_after = Pt(4)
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
                        # 同一个 list_item 内第二段不再重复标号
                        list_stack[-1] = (kind, -abs(num))
                    self._render_inline_tokens(p, children, md_path, base_size_pt=12.0)
                else:
                    p.paragraph_format.space_before = Pt(0)
                    p.paragraph_format.space_after = Pt(4)
                    self._render_inline_tokens(p, children, md_path, base_size_pt=12.0)

                i += 3  # paragraph_open, inline, paragraph_close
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
                # 用轻量段底线替代硬分割线，视觉克制
                p_hr = self.doc.add_paragraph()
                p_hr.paragraph_format.space_before = Pt(2)
                p_hr.paragraph_format.space_after = Pt(4)
                p_hr.paragraph_format.line_spacing_rule = WD_LINE_SPACING.EXACTLY
                p_hr.paragraph_format.line_spacing = Pt(6)
                ppr = p_hr._p.get_or_add_pPr()
                ppr.append(
                    parse_xml(
                        f'<w:pBdr {nsdecls("w")}>'
                        f'  <w:bottom w:val="single" w:sz="4" w:space="1" w:color="CCCCCC"/>'
                        f'</w:pBdr>'
                    )
                )
                i += 1
                continue

            if t == "html_block":
                raw_html = tok.content.strip()
                if raw_html.startswith("<!--") and raw_html.endswith("-->"):
                    i += 1
                    continue
                raise RuntimeError(f"{md_path}: 不支持的块级 HTML 语法 -> {raw_html[:80]!r}")

            raise RuntimeError(f"{md_path}: 遇到未知块级 Markdown 语法 token -> {t!r}")

    def save_deterministic(self, out_path: Path) -> str:
        """保存 .docx 并规范化 ZIP 条目顺序与时间戳，返回 SHA-256 十六进制摘要。"""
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
                info = zipfile.ZipInfo(filename=name, date_time=FIXED_ZIP_TIME)
                info.compress_type = zipfile.ZIP_DEFLATED
                info.create_system = 3
                info.external_attr = 0o644 << 16
                zout.writestr(info, data)

        final_bytes = out_buf.getvalue()
        out_path.write_bytes(final_bytes)
        return hashlib.sha256(final_bytes).hexdigest()


def export_preview_pdf_via_word(docx_path: Path, pdf_path: Path) -> None:
    """可选：复制 .docx 到临时文件，调用 Microsoft Word COM 更新目录域并导出预览 PDF。

    绝不原地修改确定性 .docx 本体，从而完全保留原 .docx 的 SHA-256 逐字节可复现性。
    """
    import win32com.client  # type: ignore

    with tempfile.TemporaryDirectory() as tmpdir:
        tmp_docx = Path(tmpdir) / docx_path.name
        shutil.copy2(docx_path, tmp_docx)
        word = win32com.client.DispatchEx("Word.Application")
        word.Visible = False
        word.DisplayAlerts = 0
        doc = None
        try:
            doc = word.Documents.Open(str(tmp_docx.resolve()), ReadOnly=False, ConfirmConversions=False)
            doc.Fields.Update()
            for toc in doc.TablesOfContents:
                toc.Update()
            pdf_path.parent.mkdir(parents=True, exist_ok=True)
            # 17 = wdFormatPDF
            doc.SaveAs2(str(pdf_path.resolve()), FileFormat=17)
        finally:
            if doc is not None:
                doc.Close(False)
            word.Quit()


def load_cover_config(cover_path: str | None) -> dict[str, str]:
    """加载封面配置（缺省保留模板默认项，绝不猜测空白项）。"""
    cfg = dict(DEFAULT_COVER)
    if cover_path:
        p = Path(cover_path)
        if not p.is_file():
            raise RuntimeError(f"找不到封面配置文件：{p}")
        data = json.loads(p.read_text(encoding="utf-8"))
        if not isinstance(data, dict):
            raise RuntimeError("封面配置文件顶层必须为 JSON 对象")
        for k, v in data.items():
            if v is not None:
                cfg[str(k)] = str(v)
    return cfg


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="生成确定性 PL/0 Lens 课程设计总报告 Word 文档（.docx）")
    parser.add_argument("--out", required=True, help="输出目录（建议使用仓库外目录如 D:\\compiler-principle\\final-deliverables）")
    parser.add_argument("--cover", default=None, help="可选封面字段 JSON 配置文件路径")
    parser.add_argument("--final", action="store_true", help="终稿模式：启用全部完备性闸门校验")
    parser.add_argument("--preview-pdf", action="store_true", help="附加使用本机 Word COM 更新目录并导出预览 PDF")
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
    builder.add_cover_page()
    builder.add_toc_and_mapping_page()

    for spec in BOOK_PLAN:
        builder.render_chapter(spec)

    sha256_hex = builder.save_deterministic(out_docx)
    print(f"[成功] 已生成 Word 总报告：{out_docx}")
    print(f"[SHA-256] {sha256_hex}")

    if args.preview_pdf:
        pdf_path = out_docx.with_suffix(".pdf")
        export_preview_pdf_via_word(out_docx, pdf_path)
        print(f"[成功] 已导出预览 PDF：{pdf_path}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
