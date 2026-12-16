#!/usr/bin/env python3
"""报告插图自动生成器（纯 Python 标准库，零外部依赖、零网络依赖）。

用法：
    python tools/report/figures.py --pl0 <pl0 可执行文件路径> [--out docs/report/figures]

生成内容：
  1. railroad/*.svg（含 overview.svg 与 index.md）：调用 `pl0 grammar --railroad` 生成；
  2. 阶乘贯穿例（examples/fact.pl0）5 张电子版整图（同步导出 .svg 与 .dot）：
     - fact_parse_tree.{svg,dot}      具体分析树
     - fact_ast.{svg,dot}             抽象语法树（AST）
     - fact_annotated_tree.{svg,dot}  带注释分析树
     - fact_attribute_graph.{svg,dot} 属性依赖与回填图（正交走廊路由，严格 0 边穿节点）
     - fact_cfg.{svg,dot}             四元式基本块与控制流图（最长路径分层，严格 0 边穿块）
  3. 阶乘贯穿例 4 张纸质打印版局部子图（聚焦 fact 过程第 6–7 行 if 语句，A4 160mm 清晰可读）：
     - fact_parse_tree_if.svg
     - fact_ast_if.svg
     - fact_annotated_tree_if.svg
     - fact_attribute_graph_if.svg
  4. 系统总体架构图与运行流程图：
     - architecture.svg
     - runtime_flow.svg
  5. README.md                        插图清单（区分电子版整图与打印版局部图，全部计数动态生成）
"""

from __future__ import annotations

import argparse
from collections import defaultdict
import json
from pathlib import Path
import subprocess
import sys
from typing import Any
from xml.sax.saxutils import escape as _xml_escape

SANS_FONT = "'Noto Sans CJK SC', 'Microsoft YaHei', 'PingFang SC', 'SimHei', sans-serif"
MONO_FONT = "'JetBrains Mono', 'Consolas', 'Noto Sans Mono CJK SC', 'Courier New', monospace"

# 与 include/pl0/quad.hpp 中 QOp 枚举顺序严格一致（0..29），取余统一使用 mod
QOP_NAMES: tuple[str, ...] = (
    "+", "-", "*", "/", "mod", "neg", "odd", ":=",
    "j", "j=", "j<>", "j<", "j<=", "j>", "j>=", "jz",
    "label", "param", "call", "ret", "enter", "read", "write", "nop",
    "retval", "loadidx", "storeidx", "addr", "loadind", "storeind",
)

COND_JUMP_OPS = {9, 10, 11, 12, 13, 14, 15}  # JEq..JGe, Jz
UNCOND_JUMP_OP = 8  # Jmp
RET_OP = 19  # Ret


def xml_esc(text: str) -> str:
    """严格 XML 转义（含单双引号）。"""
    return _xml_escape(text, {'"': "&quot;", "'": "&#39;"})


def dot_esc(text: str) -> str:
    """Graphviz DOT 双引号字符串转义。"""
    return (
        text.replace("\\", "\\\\")
        .replace('"', '\\"')
        .replace("\n", "\\n")
    )


def est_width(text: str, mono: bool = False, font_size: int = 12) -> int:
    """确定性估算文本像素宽度（返回偶数整数）。"""
    scale = font_size / 12.0
    total = 0.0
    for ch in text:
        code = ord(ch)
        if code < 128:
            total += (7.6 if mono else 7.0) * scale
        else:
            total += 13.0 * scale
    w = int(total + 0.999)
    return w + (w & 1)


def write_utf8_lf(path: Path, content: str) -> None:
    """以 UTF-8 无 BOM、纯 LF 换行写出文件。"""
    path.parent.mkdir(parents=True, exist_ok=True)
    normalized = content.replace("\r\n", "\n").replace("\r", "\n")
    with path.open("w", encoding="utf-8", newline="\n") as fp:
        fp.write(normalized)


def run_pl0(pl0_bin: Path, args: list[str], cwd: Path) -> str:
    """运行 pl0 子进程并返回 UTF-8 标准输出。"""
    cmd = [str(pl0_bin), *args]
    proc = subprocess.run(
        cmd,
        cwd=str(cwd),
        capture_output=True,
        check=False,
    )
    if proc.returncode != 0:
        stderr_text = proc.stderr.decode("utf-8", errors="replace")
        stdout_text = proc.stdout.decode("utf-8", errors="replace")
        raise RuntimeError(
            f"命令失败（exit={proc.returncode}）：{' '.join(cmd)}\n"
            f"stdout:\n{stdout_text}\nstderr:\n{stderr_text}"
        )
    return proc.stdout.decode("utf-8")


# ============================================================================
# 精确几何碰撞自检：断言任何边折线段不穿过任何非端点节点包围盒
# ============================================================================

def _segment_intersects_rect(
    p1: tuple[int, int],
    p2: tuple[int, int],
    rect: tuple[int, int, int, int],
) -> bool:
    """Liang-Barsky 精确线段-闭矩形相交判定。"""
    x1, y1 = float(p1[0]), float(p1[1])
    x2, y2 = float(p2[0]), float(p2[1])
    rx, ry, rw, rh = rect
    xmin, ymin, xmax, ymax = float(rx), float(ry), float(rx + rw), float(ry + rh)

    dx = x2 - x1
    dy = y2 - y1
    t0, t1 = 0.0, 1.0
    for p, q in (
        (-dx, x1 - xmin),
        (dx, xmax - x1),
        (-dy, y1 - ymin),
        (dy, ymax - y1),
    ):
        if p == 0.0:
            if q < 0.0:
                return False
        else:
            r = q / p
            if p < 0.0:
                if r > t1:
                    return False
                if r > t0:
                    t0 = r
            else:
                if r < t0:
                    return False
                if r < t1:
                    t1 = r
    return t0 <= t1


def assert_zero_edge_node_intersections(
    graph_name: str,
    node_rects: dict[Any, tuple[int, int, int, int]],
    routed_edges: list[tuple[Any, Any, list[tuple[int, int]]]],
) -> None:
    """遍历所有边折线段与全部非端点节点，断言相交数量严格为 0。"""
    violations: list[str] = []
    for u, v, pts in routed_edges:
        for seg_idx in range(len(pts) - 1):
            p1, p2 = pts[seg_idx], pts[seg_idx + 1]
            for nid, rect in node_rects.items():
                if nid == u or nid == v:
                    continue
                if _segment_intersects_rect(p1, p2, rect):
                    violations.append(
                        f"{graph_name}: edge ({u}->{v}) seg {p1}->{p2} crosses node {nid} rect={rect}"
                    )
                    if len(violations) >= 10:
                        break
            if len(violations) >= 10:
                break
        if len(violations) >= 10:
            break
    if violations:
        raise RuntimeError("检测到边穿过非端点节点：\n" + "\n".join(violations))


def polyline_path_d(pts: list[tuple[int, int]]) -> str:
    """将折线点集格式化为确定性 SVG path d 属性。"""
    parts = [f"M {pts[0][0]} {pts[0][1]}"]
    for x, y in pts[1:]:
        parts.append(f"L {x} {y}")
    return " ".join(parts)


def svg_header(width: int, height: int, extra_css: str = "") -> list[str]:
    """统一黑白打印友好的 SVG 头部与样式定义（零外链/脚本/外部字体）。"""
    return [
        '<?xml version="1.0" encoding="UTF-8"?>',
        (
            f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" '
            f'viewBox="0 0 {width} {height}">'
        ),
        "  <defs>",
        (
            '    <marker id="arrow" viewBox="0 0 10 10" refX="9" refY="5" '
            'markerWidth="7" markerHeight="7" orient="auto-start-reverse">'
        ),
        '      <path d="M 0 1 L 10 5 L 0 9 z" fill="#111111"/>',
        "    </marker>",
        "  </defs>",
        "  <style>",
        "    .bg { fill: #ffffff; }",
        f"    .fig-title {{ font-family: {SANS_FONT}; font-size: 16px; font-weight: 700; fill: #111111; }}",
        f"    .fig-sub {{ font-family: {SANS_FONT}; font-size: 12px; fill: #444444; }}",
        f"    .sec-title {{ font-family: {SANS_FONT}; font-size: 14px; font-weight: 700; fill: #111111; }}",
        f"    .label {{ font-family: {SANS_FONT}; font-size: 12px; fill: #111111; }}",
        f"    .label-b {{ font-family: {SANS_FONT}; font-size: 12px; font-weight: 700; fill: #111111; }}",
        f"    .mono {{ font-family: {MONO_FONT}; font-size: 11px; fill: #111111; }}",
        f"    .mono-b {{ font-family: {MONO_FONT}; font-size: 11px; font-weight: 700; fill: #111111; }}",
        f"    .small {{ font-family: {SANS_FONT}; font-size: 10px; fill: #333333; }}",
        f"    .edge-label {{ font-family: {MONO_FONT}; font-size: 10px; font-weight: 700; fill: #111111; }}",
        "    .box { fill: #ffffff; stroke: #111111; stroke-width: 1.5; }",
        "    .box-tint { fill: #f3f4f6; stroke: #111111; stroke-width: 1.5; }",
        "    .box-dark { fill: #e5e7eb; stroke: #111111; stroke-width: 1.8; }",
        "    .box-dash { fill: #ffffff; stroke: #333333; stroke-width: 1.3; stroke-dasharray: 5,3; }",
        "    .edge { fill: none; stroke: #111111; stroke-width: 1.4; stroke-linejoin: round; }",
        "    .edge-muted { fill: none; stroke: #444444; stroke-width: 1.2; stroke-linejoin: round; }",
        "    .edge-bp { fill: none; stroke: #111111; stroke-width: 1.8; stroke-dasharray: 6,3; stroke-linejoin: round; }",
        "    .divider { stroke: #9ca3af; stroke-width: 1; }",
        extra_css,
        "  </style>",
        f'  <rect class="bg" x="0" y="0" width="{width}" height="{height}"/>',
    ]


# ============================================================================
# 1. 横向 Tidy 层次树（电子版整图）与 紧凑阶梯缩进树（打印版局部图）
# ============================================================================

def render_horizontal_tree(
    title: str,
    subtitle: str,
    nodes_by_id: dict[int, dict[str, Any]],
    root_id: int,
    node_renderer,
    dot_graph_name: str,
) -> tuple[str, str]:
    """将任意树按自左向右分层排列为紧凑不重叠 SVG，同时生成对应 DOT 文本。"""
    info: dict[int, dict[str, Any]] = {}
    depth_of: dict[int, int] = {}

    def walk_measure(nid: int, depth: int) -> None:
        depth_of[nid] = depth
        node = nodes_by_id[nid]
        lines, box_class, rounded = node_renderer(node)
        max_lw = 0
        for idx, (text, is_mono) in enumerate(lines):
            fs = 11 if (idx == 0 and not is_mono) else 10
            max_lw = max(max_lw, est_width(text, mono=is_mono, font_size=fs))
        box_w = max(56, max_lw + 18)
        box_h = 12 + len(lines) * 15
        info[nid] = {
            "lines": lines,
            "box_class": box_class,
            "rounded": rounded,
            "w": box_w,
            "h": box_h,
            "children": [c for c in node["children"] if c in nodes_by_id],
        }
        for c in info[nid]["children"]:
            walk_measure(c, depth + 1)

    walk_measure(root_id, 0)

    col_w: dict[int, int] = defaultdict(int)
    for nid, d in depth_of.items():
        col_w[d] = max(col_w[d], info[nid]["w"])

    col_gap = 28
    pad_x = 24
    header_h = 62
    v_gap = 8

    col_x: dict[int, int] = {}
    cur_x = pad_x
    for d in sorted(col_w.keys()):
        col_x[d] = cur_x
        cur_x += col_w[d] + col_gap
    total_w = max(720, cur_x - col_gap + pad_x)

    pos_y: dict[int, int] = {}
    cursor_y = header_h

    def assign_y(nid: int) -> tuple[int, int]:
        nonlocal cursor_y
        nd = info[nid]
        children = nd["children"]
        if not children:
            top = cursor_y
            cy = top + nd["h"] // 2
            pos_y[nid] = cy
            cursor_y = top + nd["h"] + v_gap
            return top, top + nd["h"]
        child_tops: list[int] = []
        child_bots: list[int] = []
        for c in children:
            ct, cb = assign_y(c)
            child_tops.append(ct)
            child_bots.append(cb)
        span_top = child_tops[0]
        span_bot = child_bots[-1]
        cy = (pos_y[children[0]] + pos_y[children[-1]]) // 2
        top = min(span_top, cy - nd["h"] // 2)
        bot = max(span_bot, cy + (nd["h"] + 1) // 2)
        if top < span_top:
            shift = span_top - top
            cy += shift
            bot += shift
        pos_y[nid] = cy
        cursor_y = max(cursor_y, bot + v_gap)
        return min(span_top, cy - nd["h"] // 2), max(span_bot, cy + (nd["h"] + 1) // 2)

    assign_y(root_id)
    total_h = cursor_y + 18

    svg = svg_header(total_w, total_h)
    svg.append(f'  <text class="fig-title" x="{pad_x}" y="28">{xml_esc(title)}</text>')
    svg.append(f'  <text class="fig-sub" x="{pad_x}" y="47">{xml_esc(subtitle)}</text>')
    svg.append(f'  <line class="divider" x1="{pad_x}" y1="54" x2="{total_w - pad_x}" y2="54"/>')

    svg.append('  <g class="edges">')

    def draw_edges(nid: int) -> None:
        d = depth_of[nid]
        x1 = col_x[d] + info[nid]["w"]
        y1 = pos_y[nid]
        for c in info[nid]["children"]:
            cd = depth_of[c]
            x2 = col_x[cd]
            y2 = pos_y[c]
            mx = (x1 + x2) // 2
            svg.append(
                f'    <path class="edge-muted" d="M {x1} {y1} C {mx} {y1}, {mx} {y2}, {x2} {y2}"/>'
            )
            draw_edges(c)

    draw_edges(root_id)
    svg.append("  </g>")

    svg.append('  <g class="nodes">')

    def draw_nodes(nid: int) -> None:
        d = depth_of[nid]
        nd = info[nid]
        x = col_x[d]
        y = pos_y[nid] - nd["h"] // 2
        rx = nd["rounded"]
        svg.append(
            f'    <rect class="{nd["box_class"]}" x="{x}" y="{y}" '
            f'width="{nd["w"]}" height="{nd["h"]}" rx="{rx}" ry="{rx}"/>'
        )
        ty = y + 15
        for idx, (text, is_mono) in enumerate(nd["lines"]):
            cls = "mono" if is_mono else ("label-b" if idx == 0 else "small")
            svg.append(
                f'    <text class="{cls}" x="{x + 9}" y="{ty}">{xml_esc(text)}</text>'
            )
            ty += 15
        for c in nd["children"]:
            draw_nodes(c)

    draw_nodes(root_id)
    svg.append("  </g>")
    svg.append("</svg>")

    dot_lines = [
        f"digraph {dot_graph_name} {{",
        "  rankdir=LR;",
        '  node [shape=box, style="rounded", fontname="Noto Sans CJK SC"];',
    ]
    for nid in sorted(info.keys()):
        lbl = "\n".join(text for text, _ in info[nid]["lines"])
        shape = "box" if info[nid]["rounded"] <= 4 else "ellipse"
        dot_lines.append(f'  n{nid} [shape={shape}, label="{dot_esc(lbl)}"];')
    for nid in sorted(info.keys()):
        for c in info[nid]["children"]:
            dot_lines.append(f"  n{nid} -> n{c};")
    dot_lines.append("}")
    return "\n".join(svg) + "\n", "\n".join(dot_lines) + "\n"


def render_indented_tree_svg(
    title: str,
    subtitle: str,
    nodes_by_id: dict[int, dict[str, Any]],
    root_id: int,
    node_renderer,
    collapsed_notes: dict[int, str] | None = None,
    min_width: int = 760,
) -> str:
    """纸质打印版紧凑阶梯缩进树：每层固定缩进，满足 A4 160mm 单页高度 <= 230mm 且字号 >= 6.0pt。"""
    indent_step = 22
    pad_x = 20
    header_h = 62
    row_h = 21
    v_gap = 3
    collapsed_notes = collapsed_notes or {}

    rows: list[dict[str, Any]] = []

    def walk(nid: int, depth: int, parent_id: int | None) -> None:
        node = nodes_by_id[nid]
        if nid in collapsed_notes:
            head_text = collapsed_notes[nid]
            head_mono = False
            box_cls = "box-dash"
            rx = 4
            attr_str = ""
        else:
            lines, box_cls, rx = node_renderer(node)
            head_text, head_mono = lines[0]
            attr_texts = [t for t, _ in lines[1:]]
            attr_str = "  |  ".join(attr_texts)

        head_w = max(52, est_width(head_text, mono=head_mono, font_size=12) + 16)
        attr_w = est_width(attr_str, mono=True, font_size=11) + 14 if attr_str else 0
        x = pad_x + depth * indent_step
        rows.append(
            {
                "id": nid,
                "parent": parent_id,
                "depth": depth,
                "x": x,
                "w": head_w,
                "h": row_h,
                "box_cls": box_cls,
                "rx": rx,
                "head_text": head_text,
                "head_mono": head_mono,
                "attr_str": attr_str,
                "right": x + head_w + attr_w,
            }
        )
        if nid in collapsed_notes:
            return
        for c in node["children"]:
            if c in nodes_by_id:
                walk(c, depth + 1, nid)

    walk(root_id, 0, None)

    cur_y = header_h
    for r in rows:
        r["y"] = cur_y
        r["cy"] = cur_y + r["h"] // 2
        cur_y += r["h"] + v_gap

    max_right = max((r["right"] for r in rows), default=min_width)
    total_w = max(min_width, max_right + pad_x)
    total_h = cur_y + 14

    svg = svg_header(total_w, total_h)
    svg.append(f'  <text class="fig-title" x="{pad_x}" y="27">{xml_esc(title)}</text>')
    svg.append(f'  <text class="fig-sub" x="{pad_x}" y="46">{xml_esc(subtitle)}</text>')
    svg.append(f'  <line class="divider" x1="{pad_x}" y1="54" x2="{total_w - pad_x}" y2="54"/>')

    children_by_parent: dict[int, list[dict[str, Any]]] = defaultdict(list)
    for r in rows:
        if r["parent"] is not None:
            children_by_parent[r["parent"]].append(r)

    svg.append('  <g class="tree-lines">')
    for r in rows:
        kids = children_by_parent.get(r["id"], [])
        if not kids:
            continue
        trunk_x = r["x"] + 10
        y_start = r["y"] + r["h"]
        y_end = kids[-1]["cy"]
        svg.append(
            f'    <line class="edge-muted" x1="{trunk_x}" y1="{y_start}" x2="{trunk_x}" y2="{y_end}"/>'
        )
        for k in kids:
            svg.append(
                f'    <line class="edge-muted" x1="{trunk_x}" y1="{k["cy"]}" x2="{k["x"]}" y2="{k["cy"]}"/>'
            )
    svg.append("  </g>")

    svg.append('  <g class="nodes">')
    for r in rows:
        svg.append(
            f'    <rect class="{r["box_cls"]}" x="{r["x"]}" y="{r["y"]}" '
            f'width="{r["w"]}" height="{r["h"]}" rx="{r["rx"]}" ry="{r["rx"]}"/>'
        )
        cls = "mono-b" if r["head_mono"] else "label-b"
        svg.append(
            f'    <text class="{cls}" x="{r["x"] + r["w"] // 2}" y="{r["y"] + 15}" '
            f'text-anchor="middle">{xml_esc(r["head_text"])}</text>'
        )
        if r["attr_str"]:
            svg.append(
                f'    <text class="mono" x="{r["x"] + r["w"] + 8}" y="{r["y"] + 15}">'
                f'{xml_esc(r["attr_str"])}</text>'
            )
    svg.append("  </g>")
    svg.append("</svg>")
    return "\n".join(svg) + "\n"


# ============================================================================
# 2. 自顶向下 Tidy 树渲染器（用于 AST 整图与打印版局部子图）
# ============================================================================

def render_ast_tree(
    ast_nodes: list[dict[str, Any]],
    symtab: list[dict[str, Any]],
    root_id: int | None = None,
    title: str = "阶乘贯穿例（examples/fact.pl0）抽象语法树（AST）",
    subtitle_prefix: str = "由 pl0 dump --what=ast --profile=advanced 真实数据生成",
    dot_name: str = "fact_ast",
) -> tuple[str, str]:
    """为 AST 或其子树生成自顶向下不重叠 SVG 与 DOT。"""
    sym_names = {s["id"]: s["name"] for s in symtab}
    nodes_by_id = {n["id"]: n for n in ast_nodes}
    if root_id is None:
        roots = [n["id"] for n in ast_nodes if n["parent"] is None]
        if not roots:
            raise RuntimeError("AST 缺少根节点")
        root_id = roots[0]

    info: dict[int, dict[str, Any]] = {}
    depth_of: dict[int, int] = {}

    def measure(nid: int, depth: int) -> None:
        depth_of[nid] = depth
        n = nodes_by_id[nid]
        kind = n["kind"]
        lines: list[tuple[str, bool]] = [(kind, False)]
        detail = ""
        if n.get("text") is not None:
            detail = str(n["text"])
            if n.get("sym") is not None:
                detail += f" (s{n['sym']})"
        elif n.get("sym") is not None:
            sid = n["sym"]
            detail = f"{sym_names.get(sid, '')} (s{sid})"
        if detail:
            lines.append((detail, True))

        w = max(58, max(est_width(t, mono=m, font_size=11) for t, m in lines) + 16)
        h = 12 + len(lines) * 16
        is_leaf = not n["children"]
        box_cls = "box" if is_leaf else "box-tint"
        rx = 12 if is_leaf else 4
        info[nid] = {
            "lines": lines,
            "w": w,
            "h": h,
            "box_class": box_cls,
            "rx": rx,
            "children": [c for c in n["children"] if c in nodes_by_id],
        }
        for c in info[nid]["children"]:
            measure(c, depth + 1)

    measure(root_id, 0)

    row_h: dict[int, int] = defaultdict(int)
    for nid, d in depth_of.items():
        row_h[d] = max(row_h[d], info[nid]["h"])

    pad_x = 24
    header_h = 66
    v_gap = 32
    h_gap = 12

    row_y: dict[int, int] = {}
    cur_y = header_h
    for d in sorted(row_h.keys()):
        row_y[d] = cur_y
        cur_y += row_h[d] + v_gap
    total_h = cur_y - v_gap + 24

    pos_x: dict[int, int] = {}
    cursor_x = pad_x

    def assign_x(nid: int) -> tuple[int, int]:
        nonlocal cursor_x
        nd = info[nid]
        children = nd["children"]
        if not children:
            left = cursor_x
            cx = left + nd["w"] // 2
            pos_x[nid] = cx
            cursor_x = left + nd["w"] + h_gap
            return left, left + nd["w"]
        spans = [assign_x(c) for c in children]
        span_l = spans[0][0]
        span_r = spans[-1][1]
        cx = (pos_x[children[0]] + pos_x[children[-1]]) // 2
        left = cx - nd["w"] // 2
        if left < span_l:
            shift = span_l - left
            cx += shift
            left += shift
        pos_x[nid] = cx
        right = max(span_r, left + nd["w"])
        cursor_x = max(cursor_x, right + h_gap)
        return min(span_l, left), right

    assign_x(root_id)
    total_w = max(620, cursor_x - h_gap + pad_x)

    subtitle = (
        f"{subtitle_prefix}，共 {len(info)} 个语义节点"
        "（灰底为内部构型，圆角白框为符号/字面量叶子，括号内为 SymId）"
    )
    svg = svg_header(total_w, total_h)
    svg.append(f'  <text class="fig-title" x="{pad_x}" y="28">{xml_esc(title)}</text>')
    svg.append(f'  <text class="fig-sub" x="{pad_x}" y="47">{xml_esc(subtitle)}</text>')
    svg.append(f'  <line class="divider" x1="{pad_x}" y1="56" x2="{total_w - pad_x}" y2="56"/>')

    svg.append('  <g class="edges">')

    def draw_edges(nid: int) -> None:
        d = depth_of[nid]
        x1 = pos_x[nid]
        y1 = row_y[d] + info[nid]["h"]
        for c in info[nid]["children"]:
            cd = depth_of[c]
            x2 = pos_x[c]
            y2 = row_y[cd]
            my = (y1 + y2) // 2
            svg.append(
                f'    <path class="edge" d="M {x1} {y1} C {x1} {my}, {x2} {my}, {x2} {y2}"/>'
            )
            draw_edges(c)

    draw_edges(root_id)
    svg.append("  </g>")

    svg.append('  <g class="nodes">')

    def draw_nodes(nid: int) -> None:
        d = depth_of[nid]
        nd = info[nid]
        x = pos_x[nid] - nd["w"] // 2
        y = row_y[d]
        svg.append(
            f'    <rect class="{nd["box_class"]}" x="{x}" y="{y}" '
            f'width="{nd["w"]}" height="{nd["h"]}" rx="{nd["rx"]}" ry="{nd["rx"]}"/>'
        )
        ty = y + 16
        for idx, (text, is_mono) in enumerate(nd["lines"]):
            cls = "mono" if is_mono else "label-b"
            svg.append(
                f'    <text class="{cls}" x="{pos_x[nid]}" y="{ty}" text-anchor="middle">'
                f"{xml_esc(text)}</text>"
            )
            ty += 16
        for c in nd["children"]:
            draw_nodes(c)

    draw_nodes(root_id)
    svg.append("  </g>")
    svg.append("</svg>")

    dot = [
        f"digraph {dot_name} {{",
        "  rankdir=TB;",
        '  node [shape=box, style="rounded", fontname="Noto Sans CJK SC"];',
    ]
    for nid in sorted(info.keys()):
        lbl = "\n".join(t for t, _ in info[nid]["lines"])
        dot.append(f'  a{nid} [label="{dot_esc(lbl)}"];')
    for nid in sorted(info.keys()):
        for c in info[nid]["children"]:
            dot.append(f"  a{nid} -> a{c};")
    dot.append("}")
    return "\n".join(svg) + "\n", "\n".join(dot) + "\n"


# ============================================================================
# 3. 属性依赖与回填 DAG 正交走廊路由渲染器（严格 0 边穿非端点节点）
# ============================================================================

def render_attribute_graph(
    attrs: list[dict[str, Any]],
    edges: list[dict[str, Any]],
    parse_nodes: list[dict[str, Any]],
    title: str,
    dot_name: str,
    compact_for_print: bool = False,
) -> tuple[str, str]:
    """分层正交走廊布局：剥离孤立属性至底部附注区，所有跨层边与回填边走专属空白走廊，严格 0 穿节点。"""
    parse_by_id = {n["id"]: n for n in parse_nodes}
    attr_ids_set = {a["id"] for a in attrs}
    valid_edges = [e for e in edges if e["from"] in attr_ids_set and e["to"] in attr_ids_set]

    outgoing: dict[int, list[dict[str, Any]]] = defaultdict(list)
    incoming: dict[int, list[dict[str, Any]]] = defaultdict(list)
    for e in valid_edges:
        outgoing[e["from"]].append(e)
        incoming[e["to"]].append(e)

    connected = [a for a in attrs if outgoing[a["id"]] or incoming[a["id"]]]
    isolated = [a for a in attrs if not outgoing[a["id"]] and not incoming[a["id"]]]

    # 按最长路径深度分层（属性 id 满足 from < to）
    layer: dict[int, int] = {}
    for a in sorted(connected, key=lambda x: x["id"]):
        aid = a["id"]
        if not incoming[aid]:
            layer[aid] = 0
        else:
            layer[aid] = max(layer[e["from"]] + 1 for e in incoming[aid])

    layers_map: dict[int, list[int]] = defaultdict(list)
    for a in connected:
        layers_map[layer[a["id"]]].append(a["id"])

    # 同层 barycenter 排序（确定性）
    order_in_layer: dict[int, int] = {}
    for lv in sorted(layers_map.keys()):
        if lv == 0:
            layers_map[lv].sort()
        else:
            def bary(aid: int) -> tuple[float, int]:
                preds = [order_in_layer[e["from"]] for e in incoming[aid]]
                return (sum(preds) / len(preds) if preds else 0.0, aid)
            layers_map[lv].sort(key=bary)
        for idx, aid in enumerate(layers_map[lv]):
            order_in_layer[aid] = idx

    # 构建每个节点显示文本与尺寸
    node_meta: dict[int, dict[str, Any]] = {}
    max_val_len = 18 if compact_for_print else 24
    for a in attrs:
        aid = a["id"]
        pnode = parse_by_id.get(a["node"], {})
        if pnode.get("kind") == "Rule":
            owner = pnode.get("rule") or f"n{a['node']}"
        elif pnode.get("kind") == "Token":
            owner = f"'{pnode.get('lexeme', '')}'"
        else:
            owner = pnode.get("action") or f"n{a['node']}"
        line1 = f"#{aid} {owner}.{a['name']}"
        val_str = str(a["value"])
        if len(val_str) > max_val_len:
            val_str = val_str[: max_val_len - 3] + "..."
        line2 = f"= {val_str}"
        fs = 10
        w = max(
            106 if compact_for_print else 118,
            max(est_width(line1, mono=True, font_size=fs), est_width(line2, mono=True, font_size=fs)) + 14,
        )
        is_patched = a["name"].startswith("patched.") or any(e["is_backpatch"] for e in incoming[aid])
        node_meta[aid] = {
            "line1": line1,
            "line2": line2,
            "w": w,
            "h": 34 if compact_for_print else 38,
            "is_patched": is_patched,
        }

    # 分类边：相邻层边 vs 跨多层回填边（走顶部走廊） vs 跨多层普通边（走底部走廊）
    adj_edges: list[dict[str, Any]] = []
    top_long_edges: list[dict[str, Any]] = []
    bot_long_edges: list[dict[str, Any]] = []
    for e in valid_edges:
        span = layer[e["to"]] - layer[e["from"]]
        if span == 1:
            adj_edges.append(e)
        elif e["is_backpatch"]:
            top_long_edges.append(e)
        else:
            bot_long_edges.append(e)

    # 统计每个垂直走廊（位于层 k 右侧、层 k+1 左侧之间）需要容纳多少条垂直轨道
    gutter_tracks: dict[int, int] = defaultdict(int)
    for e in adj_edges:
        gutter_tracks[layer[e["from"]]] += 1
    for e in top_long_edges + bot_long_edges:
        gutter_tracks[layer[e["from"]]] += 1
        gutter_tracks[layer[e["to"]] - 1] += 1

    pad_x = 22
    header_h = 74
    track_step = 6 if compact_for_print else 7
    top_bus_step = 10
    bot_bus_step = 8
    v_gap = 10

    top_bus_band = (len(top_long_edges) * top_bus_step + 22) if top_long_edges else 10
    main_top_y = header_h + top_bus_band

    # 为每一层严格单列排布（彻底杜绝同层并排双列导致边穿节点）
    sorted_layers = sorted(layers_map.keys())
    col_x: dict[int, int] = {}
    col_w: dict[int, int] = {}
    gutter_left: dict[int, int] = {}
    gutter_right: dict[int, int] = {}

    cur_x = pad_x
    for idx_lv, lv in enumerate(sorted_layers):
        cw = max(node_meta[aid]["w"] for aid in layers_map[lv])
        col_x[lv] = cur_x
        col_w[lv] = cw
        if idx_lv + 1 < len(sorted_layers):
            n_tracks = max(1, gutter_tracks.get(lv, 1))
            gw = max(32, 18 + n_tracks * track_step)
            gutter_left[lv] = cur_x + cw + 9
            gutter_right[lv] = cur_x + cw + gw - 9
            cur_x += cw + gw
        else:
            cur_x += cw

    main_right_x = cur_x

    # 计算主图节点坐标
    node_rects: dict[int, tuple[int, int, int, int]] = {}
    max_main_bot = main_top_y + 40
    for lv in sorted_layers:
        cy = main_top_y
        for aid in layers_map[lv]:
            nm = node_meta[aid]
            node_rects[aid] = (col_x[lv], cy, nm["w"], nm["h"])
            cy += nm["h"] + v_gap
        max_main_bot = max(max_main_bot, cy)

    bot_bus_start_y = max_main_bot + 12
    bot_bus_band = (len(bot_long_edges) * bot_bus_step + 20) if bot_long_edges else 8
    after_main_y = bot_bus_start_y + bot_bus_band

    # 预先为每个节点的左右出/入端口按对方 Y 顺序分配偏移，避免重叠
    out_port_y: dict[tuple[int, int], int] = {}
    in_port_y: dict[tuple[int, int], int] = {}
    for aid in [a["id"] for a in connected]:
        _, ry, _, rh = node_rects[aid]
        outs = sorted(outgoing[aid], key=lambda e: (node_rects[e["to"]][1], e["to"]))
        for i, e in enumerate(outs):
            py = ry + 7 + int((rh - 14) * (i + 1) / (len(outs) + 1))
            out_port_y[(e["from"], e["to"])] = py
        ins = sorted(incoming[aid], key=lambda e: (node_rects[e["from"]][1], e["from"]))
        for i, e in enumerate(ins):
            py = ry + 7 + int((rh - 14) * (i + 1) / (len(ins) + 1))
            in_port_y[(e["from"], e["to"])] = py

    # 为每个垂直走廊顺序分配不重合的 x 坐标
    gutter_cursor: dict[int, int] = {lv: gutter_left[lv] for lv in gutter_left}

    def alloc_gutter_x(lv: int) -> int:
        gx = gutter_cursor[lv]
        gutter_cursor[lv] = min(gutter_right[lv], gx + track_step)
        return gx

    routed_normal: list[tuple[int, int, list[tuple[int, int]]]] = []
    routed_bp: list[tuple[int, int, list[tuple[int, int]]]] = []

    # 1. 相邻层边（3 段正交折线）
    for e in sorted(adj_edges, key=lambda x: (layer[x["from"]], node_rects[x["from"]][1], x["to"])):
        u, v = e["from"], e["to"]
        ux, _, uw, _ = node_rects[u]
        vx, _, _, _ = node_rects[v]
        y1 = out_port_y[(u, v)]
        y2 = in_port_y[(u, v)]
        gx = alloc_gutter_x(layer[u])
        pts = [(ux + uw, y1), (gx, y1), (gx, y2), (vx, y2)]
        (routed_bp if e["is_backpatch"] else routed_normal).append((u, v, pts))

    # 2. 顶部跨层回填边（5 段正交折线，走顶部回填总线通道）
    for idx, e in enumerate(sorted(top_long_edges, key=lambda x: (x["from"], x["to"]))):
        u, v = e["from"], e["to"]
        ux, _, uw, _ = node_rects[u]
        vx, _, _, _ = node_rects[v]
        y1 = out_port_y[(u, v)]
        y2 = in_port_y[(u, v)]
        gx1 = alloc_gutter_x(layer[u])
        gx2 = alloc_gutter_x(layer[v] - 1)
        by = header_h + 10 + idx * top_bus_step
        pts = [(ux + uw, y1), (gx1, y1), (gx1, by), (gx2, by), (gx2, y2), (vx, y2)]
        routed_bp.append((u, v, pts))

    # 3. 底部跨层普通边（5 段正交折线，走底部跨层总线通道）
    for idx, e in enumerate(sorted(bot_long_edges, key=lambda x: (x["from"], x["to"]))):
        u, v = e["from"], e["to"]
        ux, _, uw, _ = node_rects[u]
        vx, _, _, _ = node_rects[v]
        y1 = out_port_y[(u, v)]
        y2 = in_port_y[(u, v)]
        gx1 = alloc_gutter_x(layer[u])
        gx2 = alloc_gutter_x(layer[v] - 1)
        by = bot_bus_start_y + idx * bot_bus_step
        pts = [(ux + uw, y1), (gx1, y1), (gx1, by), (gx2, by), (gx2, y2), (vx, y2)]
        routed_normal.append((u, v, pts))

    # 放置底部孤立属性附注区（网格排列，完全位于主图和总线下方，与边零交集）
    total_w = max(760 if compact_for_print else 960, main_right_x + pad_x)
    iso_box_rect: tuple[int, int, int, int] | None = None
    if isolated:
        iso_top = after_main_y + 10
        iso_inner_w = total_w - 2 * pad_x - 24
        max_iso_w = max(node_meta[a["id"]]["w"] for a in isolated)
        iso_cols = max(1, (iso_inner_w + 10) // (max_iso_w + 10))
        iso_h = node_meta[isolated[0]["id"]]["h"]
        iso_y0 = iso_top + 32
        for idx, a in enumerate(sorted(isolated, key=lambda x: x["id"])):
            r_idx = idx // iso_cols
            c_idx = idx % iso_cols
            ix = pad_x + 12 + c_idx * (max_iso_w + 10)
            iy = iso_y0 + r_idx * (iso_h + 8)
            node_rects[a["id"]] = (ix, iy, node_meta[a["id"]]["w"], iso_h)
        n_iso_rows = (len(isolated) + iso_cols - 1) // iso_cols
        iso_panel_h = 32 + n_iso_rows * (iso_h + 8) + 10
        iso_box_rect = (pad_x, iso_top, total_w - 2 * pad_x, iso_panel_h)
        total_h = iso_top + iso_panel_h + 22
    else:
        total_h = after_main_y + 20

    # 硬断言：所有连线对所有非端点节点（含孤立区节点）严格 0 相交！
    assert_zero_edge_node_intersections(dot_name, node_rects, routed_normal + routed_bp)

    bp_count = len(routed_bp)
    sub = (
        f"共 {len(attrs)} 个属性实例（连通 {len(connected)}、孤立 {len(isolated)}）、"
        f"{len(valid_edges)} 条边（其中 {bp_count} 条回填边，正交走廊路由，严格 0 边穿节点）"
    )
    svg = svg_header(total_w, total_h)
    svg.append(f'  <text class="fig-title" x="{pad_x}" y="28">{xml_esc(title)}</text>')
    svg.append(f'  <text class="fig-sub" x="{pad_x}" y="47">{xml_esc(sub)}</text>')
    svg.append(f'  <line class="edge-muted" x1="{pad_x}" y1="62" x2="{pad_x + 28}" y2="62" marker-end="url(#arrow)"/>')
    svg.append(f'  <text class="small" x="{pad_x + 34}" y="66">属性依赖边（实线）</text>')
    svg.append(f'  <line class="edge-bp" x1="{pad_x + 150}" y1="62" x2="{pad_x + 178}" y2="62" marker-end="url(#arrow)"/>')
    svg.append(f'  <text class="small" x="{pad_x + 184}" y="66">回填边（虚线加粗，顶部通道）</text>')
    svg.append(f'  <line class="divider" x1="{pad_x}" y1="70" x2="{total_w - pad_x}" y2="70"/>')

    # 画普通边与回填边
    svg.append('  <g class="edges-normal">')
    for _, _, pts in routed_normal:
        svg.append(
            f'    <path class="edge-muted" d="{polyline_path_d(pts)}" marker-end="url(#arrow)"/>'
        )
    svg.append("  </g>")

    svg.append('  <g class="edges-backpatch">')
    for _, _, pts in routed_bp:
        svg.append(
            f'    <path class="edge-bp" d="{polyline_path_d(pts)}" marker-end="url(#arrow)"/>'
        )
    svg.append("  </g>")

    # 孤立属性附注区外框
    if iso_box_rect is not None:
        ix, iy, iw, ih = iso_box_rect
        svg.append(
            f'  <rect class="box-dash" x="{ix}" y="{iy}" width="{iw}" height="{ih}" rx="6" ry="6"/>'
        )
        svg.append(
            f'  <text class="label-b" x="{ix + 12}" y="{iy + 20}">'
            f"孤立属性附注区（无入边与出边，共 {len(isolated)} 项）</text>"
        )

    # 画全部节点
    svg.append('  <g class="nodes">')
    for a in attrs:
        aid = a["id"]
        x, y, w, h = node_rects[aid]
        nm = node_meta[aid]
        cls = "box-dark" if nm["is_patched"] else "box"
        svg.append(
            f'    <rect class="{cls}" x="{x}" y="{y}" width="{w}" height="{h}" rx="4" ry="4"/>'
        )
        svg.append(f'    <text class="mono-b" x="{x + 7}" y="{y + 14}">{xml_esc(nm["line1"])}</text>')
        svg.append(f'    <text class="mono" x="{x + 7}" y="{y + 28}">{xml_esc(nm["line2"])}</text>')
    svg.append("  </g>")
    svg.append("</svg>")

    dot = [
        f"digraph {dot_name} {{",
        "  rankdir=LR;",
        '  node [shape=box, fontname="JetBrains Mono"];',
    ]
    for a in attrs:
        aid = a["id"]
        nm = node_meta[aid]
        style = ', style="filled", fillcolor="#e5e7eb"' if nm["is_patched"] else ""
        dot.append(f'  attr{aid} [label="{dot_esc(nm["line1"] + chr(10) + nm["line2"])}"{style}];')
    for e in valid_edges:
        if e["is_backpatch"]:
            p = e["patch"]
            elbl = f"bp#{p['seq']} -> q{p['target']}"
            dot.append(
                f'  attr{e["from"]} -> attr{e["to"]} [style=dashed, penwidth=2, label="{dot_esc(elbl)}"];'
            )
        else:
            dot.append(f'  attr{e["from"]} -> attr{e["to"]};')
    dot.append("}")
    return "\n".join(svg) + "\n", "\n".join(dot) + "\n"


# ============================================================================
# 4. 四元式基本块与 CFG（去回边后按最长路径分层 + 正交走廊 0 穿块）
# ============================================================================

def format_operand(opnd: dict[str, Any], sym_names: dict[int, str]) -> str:
    kind = opnd["kind"]
    val = opnd["value"]
    if kind == "None":
        return "-"
    if kind == "Const":
        return str(val)
    if kind == "Sym":
        return sym_names.get(val, f"s{val}")
    if kind == "Temp":
        return f"t{val}"
    if kind == "Label":
        return f"L{val}"
    if kind == "QuadIndex":
        return f"({val})"
    return str(val)


def format_quad(q: dict[str, Any], sym_names: dict[int, str]) -> str:
    op_idx = q["op"]
    op_name = QOP_NAMES[op_idx] if 0 <= op_idx < len(QOP_NAMES) else f"op{op_idx}"
    a1 = format_operand(q["a1"], sym_names)
    a2 = format_operand(q["a2"], sym_names)
    res = format_operand(q["res"], sym_names)
    return f"{q['index']:>2}: ({op_name}, {a1}, {a2}, {res})"


def build_function_cfg(func: dict[str, Any], sym_names: dict[int, str]) -> dict[str, Any]:
    """按首领算法划分基本块，用 DFS 区分回边，对前向 DAG 按最长路径分层。"""
    code: list[dict[str, Any]] = func["code"]
    n = len(code)
    leaders: set[int] = {0} if n > 0 else set()
    for i, q in enumerate(code):
        op = q["op"]
        if op == UNCOND_JUMP_OP or op in COND_JUMP_OPS:
            if q["res"]["kind"] == "QuadIndex":
                tgt = q["res"]["value"]
                if 0 <= tgt < n:
                    leaders.add(tgt)
            if i + 1 < n:
                leaders.add(i + 1)
        elif op == RET_OP and i + 1 < n:
            leaders.add(i + 1)

    sorted_leaders = sorted(leaders)
    idx_to_block: dict[int, int] = {}
    blocks: list[dict[str, Any]] = []
    for bid, start in enumerate(sorted_leaders):
        end = sorted_leaders[bid + 1] - 1 if bid + 1 < len(sorted_leaders) else n - 1
        for k in range(start, end + 1):
            idx_to_block[k] = bid
        lines = [format_quad(code[k], sym_names) for k in range(start, end + 1)]
        blocks.append({"id": bid, "start": start, "end": end, "lines": lines})

    edges: list[tuple[int, int, str]] = []
    adj: dict[int, list[int]] = defaultdict(list)
    for blk in blocks:
        bid = blk["id"]
        last_q = code[blk["end"]]
        op = last_q["op"]
        if op == UNCOND_JUMP_OP:
            tgt = last_q["res"]["value"]
            if tgt in idx_to_block:
                edges.append((bid, idx_to_block[tgt], "jmp"))
                adj[bid].append(idx_to_block[tgt])
        elif op in COND_JUMP_OPS:
            tgt = last_q["res"]["value"]
            if tgt in idx_to_block:
                edges.append((bid, idx_to_block[tgt], "T"))
                adj[bid].append(idx_to_block[tgt])
            if bid + 1 < len(blocks):
                edges.append((bid, bid + 1, "F"))
                adj[bid].append(bid + 1)
        elif op != RET_OP:
            if bid + 1 < len(blocks):
                edges.append((bid, bid + 1, ""))
                adj[bid].append(bid + 1)

    # DFS 识别真正的回边（目标在当前 DFS 递归栈中）
    visited: set[int] = set()
    in_stack: set[int] = set()
    back_edges: set[tuple[int, int]] = set()

    def dfs(u: int) -> None:
        visited.add(u)
        in_stack.add(u)
        for v in adj[u]:
            if v in in_stack:
                back_edges.add((u, v))
            elif v not in visited:
                dfs(v)
        in_stack.remove(u)

    for blk in blocks:
        if blk["id"] not in visited:
            dfs(blk["id"])

    # 对去除回边后的前向 DAG 按最长路径分层，保证 B3 -> B4 顺序落入严格向下分层
    layer: dict[int, int] = {blk["id"]: 0 for blk in blocks}
    fwd_edges = [(u, v) for u, v, _ in edges if (u, v) not in back_edges]
    for _ in range(len(blocks)):
        changed = False
        for u, v in fwd_edges:
            if layer[u] + 1 > layer[v]:
                layer[v] = layer[u] + 1
                changed = True
        if not changed:
            break

    proc_id = func["proc"]
    proc_name = sym_names.get(proc_id, f"proc{proc_id}")
    return {
        "proc": proc_id,
        "name": proc_name,
        "level": func["level"],
        "blocks": blocks,
        "edges": edges,
        "back_edges": back_edges,
        "layer": layer,
    }


def render_cfg(quads: list[dict[str, Any]], symtab: list[dict[str, Any]]) -> tuple[str, str]:
    """并排渲染主程序与过程 fact 的四元式基本块与 CFG（严格 0 边穿块）。"""
    sym_names = {s["id"]: s["name"] for s in symtab}
    cfgs = [build_function_cfg(fn, sym_names) for fn in quads]

    pad_x = 24
    header_h = 68
    panel_gap = 36
    row_gap = 46
    col_gap = 28

    panel_layouts: list[dict[str, Any]] = []
    cur_panel_x = pad_x
    max_panel_h = 0

    for cfg in cfgs:
        blk_size: dict[int, tuple[int, int]] = {}
        for blk in cfg["blocks"]:
            header_txt = f"B{blk['id']}  [{blk['start']}..{blk['end']}]"
            max_tw = est_width(header_txt, mono=True, font_size=11)
            for ln in blk["lines"]:
                max_tw = max(max_tw, est_width(ln, mono=True, font_size=11))
            bw = max(190, max_tw + 22)
            bh = 26 + len(blk["lines"]) * 16 + 8
            blk_size[blk["id"]] = (bw, bh)

        rows: dict[int, list[int]] = defaultdict(list)
        for blk in cfg["blocks"]:
            rows[cfg["layer"][blk["id"]]].append(blk["id"])
        for r in rows:
            rows[r].sort()

        row_widths: dict[int, int] = {}
        row_heights: dict[int, int] = {}
        for r, bids in sorted(rows.items()):
            row_widths[r] = sum(blk_size[b][0] for b in bids) + col_gap * max(0, len(bids) - 1)
            row_heights[r] = max(blk_size[b][1] for b in bids)

        inner_w = max(row_widths.values(), default=240)
        side_margin_l = 24
        side_margin_r = 46  # 右侧预留跨层边与回边专属通道
        panel_w = inner_w + side_margin_l + side_margin_r
        panel_x = cur_panel_x

        blk_pos: dict[int, tuple[int, int, int, int]] = {}
        row_top_y: dict[int, int] = {}
        row_bot_y: dict[int, int] = {}
        cur_y = header_h + 40
        for r in sorted(rows.keys()):
            bids = rows[r]
            rw = row_widths[r]
            bx = panel_x + side_margin_l + (inner_w - rw) // 2
            row_top_y[r] = cur_y
            row_bot_y[r] = cur_y + row_heights[r]
            for b in bids:
                bw, bh = blk_size[b]
                blk_pos[b] = (bx, cur_y, bw, bh)
                bx += bw + col_gap
            cur_y += row_heights[r] + row_gap

        # 计算每条边的严格无穿块正交折线
        in_edges_by_v: dict[int, list[int]] = defaultdict(list)
        out_edges_by_u: dict[int, list[int]] = defaultdict(list)
        for u, v, _ in cfg["edges"]:
            in_edges_by_v[v].append(u)
            out_edges_by_u[u].append(v)

        routed_edges: list[tuple[int, int, str, list[tuple[int, int]], tuple[int, int]]] = []
        side_lane = 0
        for u, v, lbl in cfg["edges"]:
            ux, uy, uw, uh = blk_pos[u]
            vx, vy, vw, vh = blk_pos[v]
            lu, lv = cfg["layer"][u], cfg["layer"][v]
            is_back = (u, v) in cfg["back_edges"]

            # 分配不重叠的出/入端口 x
            outs = sorted(out_edges_by_u[u], key=lambda nb: blk_pos[nb][0])
            oi = outs.index(v)
            x_out = ux + int(uw * (oi + 1) / (len(outs) + 1))

            ins = sorted(in_edges_by_v[v], key=lambda nb: blk_pos[nb][0])
            ii = ins.index(u)
            x_in = vx + int(vw * (ii + 1) / (len(ins) + 1))

            if not is_back and lv == lu + 1:
                # 相邻层正交 3 段折线，水平段严格位于两层空白间隙中
                mid_y = (row_bot_y[lu] + row_top_y[lv]) // 2
                pts = [(x_out, uy + uh), (x_out, mid_y), (x_in, mid_y), (x_in, vy)]
                lpos = ((x_out + x_in) // 2 + 6, mid_y - 5)
            elif not is_back and lv > lu + 1:
                # 跨多层前向边：走右侧空白专属走廊，绝不穿过中间层基本块
                side_x = panel_x + panel_w - 14 - side_lane * 12
                side_lane += 1
                mid_y = (row_bot_y[lv - 1] + row_top_y[lv]) // 2 + 6
                pts = [
                    (ux + uw, uy + uh // 2),
                    (side_x, uy + uh // 2),
                    (side_x, mid_y),
                    (x_in, mid_y),
                    (x_in, vy),
                ]
                lpos = (side_x - 24, (uy + uh // 2 + mid_y) // 2)
            else:
                # 真正回边：走面板最外侧走廊回到目标块右侧
                side_x = panel_x + panel_w - 12 - side_lane * 12
                side_lane += 1
                pts = [
                    (ux + uw, uy + uh // 2),
                    (side_x, uy + uh // 2),
                    (side_x, vy + vh // 2),
                    (vx + vw, vy + vh // 2),
                ]
                lpos = (side_x - 24, (uy + vy) // 2)
            routed_edges.append((u, v, lbl, pts, lpos))

        # 严格 0 边穿块几何校验
        assert_zero_edge_node_intersections(
            f"cfg:{cfg['name']}",
            blk_pos,
            [(u, v, pts) for u, v, _, pts, _ in routed_edges],
        )

        panel_h = cur_y - row_gap + 24 - header_h
        max_panel_h = max(max_panel_h, panel_h)
        panel_layouts.append(
            {
                "cfg": cfg,
                "x": panel_x,
                "y": header_h,
                "w": panel_w,
                "h": panel_h,
                "blk_pos": blk_pos,
                "routed_edges": routed_edges,
            }
        )
        cur_panel_x += panel_w + panel_gap

    total_w = cur_panel_x - panel_gap + pad_x
    total_h = header_h + max_panel_h + 24

    svg = svg_header(total_w, total_h)
    svg.append(
        f'  <text class="fig-title" x="{pad_x}" y="28">'
        "阶乘贯穿例（examples/fact.pl0）四元式基本块与控制流图（CFG）</text>"
    )
    svg.append(
        f'  <text class="fig-sub" x="{pad_x}" y="47">'
        "由 pl0 dump --what=quad,symtab --profile=advanced 真实四元式按首领算法划分，去回边后按最长路径分层"
        "（T=条件成立跳转，F=顺序落入，jmp=无条件跳转）</text>"
    )
    svg.append(f'  <line class="divider" x1="{pad_x}" y1="56" x2="{total_w - pad_x}" y2="56"/>')

    for pl in panel_layouts:
        cfg = pl["cfg"]
        px, py, pw = pl["x"], pl["y"], pl["w"]
        ph = max_panel_h
        svg.append(f'  <g class="cfg-func" data-func="{xml_esc(cfg["name"])}">')
        svg.append(
            f'    <rect class="box-dash" x="{px}" y="{py}" width="{pw}" height="{ph}" rx="6" ry="6"/>'
        )
        role_desc = "主程序" if cfg["proc"] == 0 else f"过程（level={cfg['level']}）"
        svg.append(
            f'    <text class="sec-title" x="{px + 14}" y="{py + 24}">'
            f"{xml_esc(cfg['name'])} — {role_desc}（{len(cfg['blocks'])} 个基本块）</text>"
        )

        # 绘制控制流边
        for _, _, lbl, pts, lpos in pl["routed_edges"]:
            svg.append(
                f'    <path class="edge" d="{polyline_path_d(pts)}" marker-end="url(#arrow)"/>'
            )
            if lbl:
                svg.append(
                    f'    <text class="edge-label" x="{lpos[0]}" y="{lpos[1]}">{xml_esc(lbl)}</text>'
                )

        # 绘制基本块盒
        blk_pos = pl["blk_pos"]
        for blk in cfg["blocks"]:
            bx, by, bw, bh = blk_pos[blk["id"]]
            svg.append(
                f'    <rect class="box" x="{bx}" y="{by}" width="{bw}" height="{bh}" rx="4" ry="4"/>'
            )
            svg.append(
                f'    <rect class="box-tint" x="{bx}" y="{by}" width="{bw}" height="22" rx="4" ry="4"/>'
            )
            svg.append(f'    <line class="edge" x1="{bx}" y1="{by + 22}" x2="{bx + bw}" y2="{by + 22}"/>')
            svg.append(
                f'    <text class="mono-b" x="{bx + 10}" y="{by + 15}">'
                f"B{blk['id']}  [{blk['start']}..{blk['end']}]</text>"
            )
            ly = by + 37
            for line in blk["lines"]:
                svg.append(f'    <text class="mono" x="{bx + 10}" y="{ly}">{xml_esc(line)}</text>')
                ly += 16

        svg.append("  </g>")

    svg.append("</svg>")

    dot = [
        "digraph fact_cfg {",
        "  rankdir=TB;",
        '  node [shape=record, fontname="JetBrains Mono"];',
    ]
    for cfg in cfgs:
        pfx = f"f{cfg['proc']}"
        dot.append(f"  subgraph cluster_{pfx} {{")
        dot.append(f'    label="{dot_esc(cfg["name"])}";')
        for blk in cfg["blocks"]:
            body = "\\l".join(dot_esc(ln) for ln in blk["lines"]) + "\\l"
            dot.append(
                f'    {pfx}_B{blk["id"]} [label="{{B{blk["id"]} [{blk["start"]}..{blk["end"]}]|{body}}}"];'
            )
        for u, v, lbl in cfg["edges"]:
            attr = f' [label="{dot_esc(lbl)}"]' if lbl else ""
            dot.append(f"    {pfx}_B{u} -> {pfx}_B{v}{attr};")
        dot.append("  }")
    dot.append("}")
    return "\n".join(svg) + "\n", "\n".join(dot) + "\n"


# ============================================================================
# 5. 系统总体架构图（architecture.svg）与运行流程图（runtime_flow.svg）
# ============================================================================

def render_architecture_svg() -> str:
    """由结构化模块定义程序生成系统总体架构图（全部事实表述严格对齐当前主干源码）。"""
    width = 1140
    height = 710
    svg = svg_header(width, height)

    svg.append('  <text class="fig-title" x="28" y="32">PL/0 Lens 系统总体架构图</text>')
    svg.append(
        '  <text class="fig-sub" x="28" y="52">'
        "多前端共享规范事件流与溯源 DAG · 统一四元式 IR · -O2 五趟优化 · 多目标后端与教学验证工具链</text>"
    )
    svg.append('  <line class="divider" x1="28" y1="62" x2="1112" y2="62"/>')

    def draw_group(x: int, y: int, w: int, h: int, title: str, dashed: bool = False) -> None:
        cls = "box-dash" if dashed else "box-tint"
        svg.append(f'  <rect class="{cls}" x="{x}" y="{y}" width="{w}" height="{h}" rx="6" ry="6"/>')
        svg.append(f'  <text class="sec-title" x="{x + 12}" y="{y + 22}">{xml_esc(title)}</text>')

    def draw_card(x: int, y: int, w: int, h: int, title: str, lines: list[str], dark: bool = False) -> None:
        cls = "box-dark" if dark else "box"
        svg.append(f'  <rect class="{cls}" x="{x}" y="{y}" width="{w}" height="{h}" rx="4" ry="4"/>')
        svg.append(f'  <text class="label-b" x="{x + w // 2}" y="{y + 19}" text-anchor="middle">{xml_esc(title)}</text>')
        ty = y + 36
        for ln in lines:
            svg.append(f'  <text class="small" x="{x + w // 2}" y="{ty}" text-anchor="middle">{xml_esc(ln)}</text>')
            ty += 15

    # 第 1 层：多源语言前端（A 侧）
    draw_group(28, 78, 1084, 126, "1. 前端层：PL/0 严格四引擎 + C- 前端 + 增量/对照（A 侧）")
    draw_card(44, 110, 246, 82, "PL/0 词法分析器（src/lex）", ["手写 DFA + 名字表（单遍扫描）", "正规式→NFA→最小 DFA 等价判定", "表驱动 DfaLexer 差分验证"])
    draw_card(306, 110, 274, 82, "PL/0 四引擎语法分析（src/parse）", ["① 递归下降 rd（默认） ② LL(1)", "③ SLR(1)  ④ 算符优先 opg", "内嵌严格文法 + 覆盖率 + 代价最小修复"])
    draw_card(596, 110, 240, 82, "C- 独立前端（src/cminus）", ["独立手写 DFA（含跨行块注释）", "29 条 BNF 改写与 62 候选全覆盖", "错误同步恢复与统一诊断"])
    draw_card(852, 110, 244, 82, "增量分析与对照（Q2 / Q7）", ["src/incremental 行级词法/语句级语法", "tools/flexbison Flex+Bison 对照", "src/fuzz 随机程序生成与变异对拍"])

    # 第 2 层：公共核心契约总线
    draw_card(
        28, 226, 1084, 56,
        "2. 公共核心契约与溯源总线（include/pl0/ · src/explain/prov_registry）",
        ["统一规范事件流 Event（Enter/Exit/Token/Action/Error） · 统一诊断 DiagSink（E1xxx–E3xxx） · 全链路溯源 DAG（Token → Parse → Symbol → Quad → PCode → Run）"],
        dark=True,
    )

    # 第 3 层：中端（B 侧）与优化（C 侧）
    draw_group(28, 304, 530, 156, "3. 中端层：语义、中间代码与多视图（B 侧）")
    draw_card(44, 336, 242, 112, "语义分析与符号表（src/sema）", ["分层作用域栈与引用层差计算", "说明—引用对照表（xref）", "PL/0 静态检查（S01–S08）", "C- 符号表与类型检查（E3001–E3012）"])
    draw_card(300, 336, 242, 112, "四元式翻译与多形态（src/ir）", ["自顶向下翻译器 + 拉链回填账本", "自底向上 M/N 归约回填对拍", "三元式 / 间接三元式 / 逆波兰式", "共享扩展四元式（数组/指针/返回值）"])

    draw_group(582, 304, 530, 156, "4. 优化与验证层（C 侧）")
    draw_card(598, 336, 250, 112, "四元式优化器（src/opt）", ["-O0 不优化；-O1：local / dce", "-O2：local/branch/licm/iv/dce 迭代", "基本块 DAG、活跃变量与自然循环", "含扩展四元式的函数跳过"])
    draw_card(862, 336, 234, 112, "参考解释器与差分验证（oracle/）", ["独立 Python PL/0 参考解释器", "三方差分：Oracle vs -O0/-O1/-O2", "优化收益表工具（gain_table.py）", "支持故意植错交叉检验"])

    # 第 4 层：后端（D 侧）与工具体验（全组）
    draw_group(28, 482, 530, 134, "5. 目标代码生成与执行层（D 侧）")
    draw_card(44, 514, 160, 88, "P-code 生成与 VM", ["src/backend · src/vm", "大纲 10 指令 + 3 扩展", "可逆调试与执行轨迹"])
    draw_card(216, 514, 160, 88, "WebAssembly 后端", ["src/wasm/emit_wasm", "λ 提升处理非局部访问", "Node / 浏览器实跑"])
    draw_card(388, 514, 154, 88, "LLVM IR 与 DAP", ["src/llvm/emit_llvm", "dap/ 调试适配器", "离线交互演示面板"])

    draw_group(582, 482, 530, 134, "6. 教学讲解、自测与开发体验层（A / B / C / D）")
    draw_card(598, 514, 160, 88, "讲解与视图导出", ["src/explain · pipeline", "按源码位置全链路溯源", "分析树/AST/属性图"])
    draw_card(770, 514, 160, 88, "自测与手算核对", ["src/quiz · handcheck", "11 题型确定性出题", "9 类手算核对插件"])
    draw_card(942, 514, 154, 88, "格式化、LSP 与工作台", ["src/format · src/lsp", "web/ 编译工作台", "（本地 + WASM 离线单文件）"])

    # 底部统一 CLI 入口条（不含易过时硬编码数字）
    draw_card(
        28, 636, 1084, 50,
        "统一命令行与跨平台回归底座（pl0 CLI · CTest 自动化套件 · GitHub Actions 6 项 CI：Linux GCC/Clang+ASan/Flex+Bison/Web WASM · Windows MSVC/MinGW）",
        ["run · build · exec · trace · dump · explain · quiz · check · grammar · dfa · coverage · fix · fuzz · fmt · lsp · debug · session"],
        dark=True,
    )

    arrows = [
        (280, 204, 280, 226),
        (570, 204, 570, 226),
        (860, 204, 860, 226),
        (292, 282, 292, 304),
        (558, 382, 582, 382),  # 中端 -> 优化
        (292, 460, 292, 482),  # 中端 -> 后端（-O0）
        (720, 460, 440, 482),  # 优化 -> 后端（-O1/-O2）
        (846, 460, 846, 482),  # 优化/验证 -> 工具讲解
        (558, 424, 598, 482),  # 中端多视图 -> 工具讲解
    ]
    svg.append('  <g class="flow-arrows">')
    for x1, y1, x2, y2 in arrows:
        svg.append(
            f'    <line class="edge" x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" marker-end="url(#arrow)"/>'
        )
    svg.append("  </g>")
    svg.append("</svg>")
    return "\n".join(svg) + "\n"


def render_runtime_flow_svg() -> str:
    """编译器端到端运行流程图：精确反映 fmt（前端直出）、explain/quiz/check/LSP（Module 直出）与优化/后端路径。"""
    width = 1140
    height = 850
    svg = svg_header(width, height)

    svg.append('  <text class="fig-title" x="28" y="32">PL/0 Lens 端到端编译与运行流程图</text>')
    svg.append(
        '  <text class="fig-sub" x="28" y="52">'
        "展示 PL/0 与 C- 双管线合龙、fmt 前端直出、explain/quiz/check/LSP 基于未优化 Module 引出及多目标执行路径</text>"
    )
    svg.append('  <line class="divider" x1="28" y1="62" x2="1112" y2="62"/>')

    def box(x: int, y: int, w: int, h: int, title: str, sub: str = "", cls: str = "box", rx: int = 5) -> None:
        svg.append(f'  <rect class="{cls}" x="{x}" y="{y}" width="{w}" height="{h}" rx="{rx}" ry="{rx}"/>')
        if sub:
            sub_lines = sub.splitlines()
            svg.append(f'  <text class="label-b" x="{x + w // 2}" y="{y + 20}" text-anchor="middle">{xml_esc(title)}</text>')
            ty = y + 37
            for ln in sub_lines:
                svg.append(f'  <text class="small" x="{x + w // 2}" y="{ty}" text-anchor="middle">{xml_esc(ln)}</text>')
                ty += 15
        else:
            svg.append(f'  <text class="label-b" x="{x + w // 2}" y="{y + h // 2 + 5}" text-anchor="middle">{xml_esc(title)}</text>')

    def diamond(cx: int, cy: int, rx: int, ry: int, title: str, sub: str = "") -> None:
        pts = f"{cx},{cy - ry} {cx + rx},{cy} {cx},{cy + ry} {cx - rx},{cy}"
        svg.append(f'  <polygon class="box-tint" points="{pts}"/>')
        if sub:
            svg.append(f'  <text class="label-b" x="{cx}" y="{cy - 2}" text-anchor="middle">{xml_esc(title)}</text>')
            svg.append(f'  <text class="small" x="{cx}" y="{cy + 14}" text-anchor="middle">{xml_esc(sub)}</text>')
        else:
            svg.append(f'  <text class="label-b" x="{cx}" y="{cy + 4}" text-anchor="middle">{xml_esc(title)}</text>')

    def arrow(d: str, lbl: str = "", lx: int = 0, ly: int = 0, dashed: bool = False, anchor: str = "start") -> None:
        cls = "edge-bp" if dashed else "edge"
        svg.append(f'  <path class="{cls}" d="{d}" marker-end="url(#arrow)"/>')
        if lbl:
            svg.append(
                f'  <text class="edge-label" x="{lx}" y="{ly}" text-anchor="{anchor}">{xml_esc(lbl)}</text>'
            )

    # 1. 输入与源语言判定
    box(410, 76, 320, 46, "源码输入（.pl0 / .cm）与 CLI 参数", "run / build / dump / explain / quiz / check / fmt / lsp", "box-dark", 23)
    diamond(570, 174, 122, 34, "源语言判定", "扩展名或 --lang=pl0|cminus")
    arrow("M 570 122 L 570 138")

    # 2. 左路 PL/0 管线（标题置于左上角，入口箭头避开标题文字直接落入卡片顶部）
    svg.append('  <rect class="box-dash" x="30" y="232" width="526" height="218" rx="6" ry="6"/>')
    svg.append('  <text class="sec-title" x="44" y="254">PL/0 管线（compile_source）</text>')
    box(46, 270, 232, 50, "PL/0 手写 DFA + 四引擎解析", "默认 rd，可选 ll1 / slr / opg / strict")
    box(306, 270, 234, 50, "规范事件流与语义翻译", "EventSink → 符号表/xref + 四元式 + 回填")
    box(46, 344, 146, 86, "pl0 fmt（前端直出）", "仅用词法与递归下降\n事件树无损排版\n不经 Module/优化器", "box")
    box(204, 344, 162, 86, "basic 档位产物", "events/symtab/xref\nquad/backpatch/prov\nAST · 三种 IR · 8 题型", "box")
    box(378, 344, 162, 86, "advanced 档位附加", "自底向上对拍/reductions\nannotated/attribute_graph\nexplain --at · 3 题型", "box-tint")

    # 3. 右路 C- 管线（标题置于左上角，入口箭头避开标题直接落入卡片顶部）
    svg.append('  <rect class="box-dash" x="584" y="232" width="526" height="218" rx="6" ry="6"/>')
    svg.append('  <text class="sec-title" x="598" y="254">C- 管线（compile_cminus）</text>')
    box(600, 270, 234, 50, "C- 独立词法 + 递归下降", "29 条改写 BNF + 跨行注释 + 错误恢复")
    box(860, 270, 234, 50, "C- 语义检查与延迟取值翻译", "E3001–E3012 + input()/output() + 扩展四元式")
    box(600, 356, 494, 74, "C- 共享产物与 basic 讲解入口", "复用统一 Module（RetVal / LoadIdx / StoreIdx / AddrOf / LoadInd / StoreInd）\n支持 pl0 run / build / trace / dump / explain_cminus_at --at（当前仅 basic 档位）", "box-tint")

    # 判定到左右管线（严格绕开两个分组标题文字）
    arrow("M 448 174 L 250 174 L 250 268", "PL/0（默认）", 315, 168)
    arrow("M 692 174 L 820 174 L 820 268", "C-（.cm / --lang=cminus）", 706, 168)
    # PL/0 内部流向：fmt 从词法/语法前端直出
    arrow("M 278 295 L 304 295")
    arrow("M 119 320 L 119 342", "仅语法层", 125, 336, dashed=True)
    arrow("M 423 320 L 423 332 L 285 332 L 285 342", "basic", 292, 340)
    arrow("M 423 320 L 423 332 L 459 332 L 459 342", "advanced", 464, 340)
    # C- 内部流向
    arrow("M 834 295 L 858 295")
    arrow("M 977 320 L 977 338 L 847 338 L 847 354")

    # 4. 汇合到共享未优化 Module（优化器之前）
    box(236, 484, 446, 52, "共享未优化 Module + ProvRegistry + DiagSink", "PL/0 与 C- 在此完全合龙；教学讲解/自测/手算/LSP 直接消费此层产物", "box-dark")
    arrow("M 372 450 L 372 482")
    arrow("M 847 450 L 847 468 L 600 468 L 600 482")

    # 5. 教学工具直接从未优化 Module 引出（含错亦可查 explain；C- 目前仅支持 explain）
    box(
        772, 466, 340, 88,
        "explain / quiz / check / LSP（优化器之前直出）",
        "使用未优化四元式与 ProvRegistry；explain 含错亦可查询\npl0 explain 可选经 compile_module 注入 PCode 溯源\nC- 目前仅支持 explain（quiz / check / LSP 面向 PL/0）",
        "box-tint",
    )
    # 箭头净宽 88px（682 -> 770），居中标注“未优化视图”彻底不压边线
    arrow("M 682 510 L 770 510", "未优化视图", 726, 501, dashed=True, anchor="middle")

    # 6. 错误门禁（仅管控代码生成与执行）
    diamond(480, 610, 126, 32, "存在 Error / Fatal？", "合规要求：有错不执行")
    arrow("M 480 536 L 480 576")

    # 有错停止执行
    box(772, 582, 340, 56, "停止代码生成与执行（executable = false）", "输出结构化中文诊断与源码区间\n并可经 pl0 fix 生成代价最小语法修复建议", "box")
    arrow("M 606 610 L 770 610", "是（禁止执行）", 688, 602, anchor="middle")

    # 无错进入优化器（高度增至 80px，底部留足余白绝不贴下边线）
    box(
        30, 570, 296, 80,
        "四元式优化器（src/opt）",
        "-O0 不优化；-O1：local / dce 两趟\n-O2：local/branch/licm/iv/dce 五趟迭代至收敛\n（含扩展四元式的函数跳过并记 Remark）",
        "box-tint",
    )
    arrow("M 354 610 L 328 610", "否", 341, 602, anchor="middle")

    # 7. 三个目标后端并排均分（加宽，彻底消除文字超框）
    box(30, 690, 340, 64, "P-code 生成与假想机（默认目标）", "compile_module(..., ProvRegistry*)\n支持 pl0 run / trace / 可逆 debug 与 DAP 调试", "box")
    box(400, 690, 340, 64, "WebAssembly 目标（--target=wasm）", "λ 提升处理嵌套过程非局部访问\n输出 .wasm，支持 Node 与浏览器离线演示", "box")
    box(770, 690, 340, 64, "LLVM IR 目标（--target=llvm）", "生成可由 Clang 编译执行的 .ll 目标文件\n与 P-code / Wasm / Oracle 多目标差分验证", "box")

    arrow("M 178 650 L 178 688")
    arrow("M 178 650 L 178 668 L 570 668 L 570 688")
    arrow("M 178 650 L 178 668 L 940 668 L 940 688")

    # 底部注释栏
    svg.append('  <line class="divider" x1="28" y1="778" x2="1112" y2="778"/>')
    svg.append(
        '  <text class="small" x="28" y="800">'
        "注：pl0 fmt 仅依赖前端词法与递归下降，不构建 Module；explain / quiz / check / LSP 直接基于未优化 Module 与 ProvRegistry 运行（C- 目前仅支持 explain）；"
        "</text>"
    )
    svg.append(
        '  <text class="small" x="28" y="818">'
        "参考解释器 oracle/pl0ref 独立解释执行 PL/0 源码，与 -O0/-O1/-O2 后端构成三方差分验证闭环。</text>"
    )
    svg.append("</svg>")
    return "\n".join(svg) + "\n"


# ============================================================================
# 6. 打印版局部子图提取（聚焦 examples/fact.pl0 中 fact 过程的 if 语句）
# ============================================================================

def collect_subtree_ids(nodes_by_id: dict[int, dict[str, Any]], root_id: int) -> set[int]:
    result: set[int] = set()
    stack = [root_id]
    while stack:
        nid = stack.pop()
        if nid in result or nid not in nodes_by_id:
            continue
        result.add(nid)
        for c in nodes_by_id[nid]["children"]:
            stack.append(c)
    return result


def find_fact_if_parse_root(parse_tree: list[dict[str, Any]]) -> int:
    """在 parse_tree 中定位 fact 过程第 6 行的 if Statement 节点。"""
    by_id = {n["id"]: n for n in parse_tree}
    for n in parse_tree:
        if (
            n["kind"] == "Rule"
            and n.get("rule") == "Statement"
            and n["range"]["begin"]["line"] == 6
            and any(by_id[c].get("lexeme") == "if" for c in n["children"] if c in by_id)
        ):
            return n["id"]
    raise RuntimeError("未能在 parse_tree 中找到 fact 过程第 6 行的 if 语句节点")


def find_fact_if_ast_root(ast_nodes: list[dict[str, Any]]) -> int:
    """在 ast 中定位 fact 过程第 6 行的 If 节点。"""
    for n in ast_nodes:
        if n["kind"] == "If" and n["range"]["begin"]["line"] == 6:
            return n["id"]
    raise RuntimeError("未能在 ast 中找到 fact 过程第 6 行的 If 节点")


# ============================================================================
# 7. 主入口与动态 README 索引生成
# ============================================================================

def generate_all(pl0_bin: Path, repo_root: Path, out_dir: Path) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    railroad_dir = out_dir / "railroad"

    # 1. 调用 pl0 grammar --railroad 生成全部 35 张语法图 + overview.svg + index.md
    run_pl0(pl0_bin, ["grammar", "--railroad", "-o", str(railroad_dir)], cwd=repo_root)

    # 2. 调用 pl0 dump 获取 examples/fact.pl0 全部内部视图真实 JSON
    fact_path = repo_root / "examples" / "fact.pl0"
    dump_raw = run_pl0(
        pl0_bin,
        [
            "dump",
            str(fact_path),
            "--what=parse_tree,ast,annotated_tree,attribute_graph,quad,symtab",
            "--profile=advanced",
            "--json",
        ],
        cwd=repo_root,
    )
    data = json.loads(dump_raw)

    pt_list: list[dict[str, Any]] = data["parse_tree"]
    pt_nodes = {n["id"]: n for n in pt_list}
    pt_root = next(n["id"] for n in pt_list if n["parent"] is None)

    def render_pt_node(n: dict[str, Any]) -> tuple[list[tuple[str, bool]], str, int]:
        kind = n["kind"]
        if kind == "Rule":
            if not n["children"]:
                return [(f"{n['rule']} (ε)", False)], "box-dash", 4
            return [(str(n["rule"]), False)], "box-tint", 4
        if kind == "Token":
            lex = n.get("lexeme") or "EOF"
            return [(f"'{lex}'", True)], "box", 12
        return [(str(n.get("action") or "@"), True)], "box-dark", 10

    # 2a. 电子版具体分析树整图
    pt_svg, pt_dot = render_horizontal_tree(
        "阶乘贯穿例（examples/fact.pl0）具体分析树（Parse Tree）",
        f"由 pl0 dump --what=parse_tree --profile=advanced 真实数据生成，共 {len(pt_nodes)} 个节点"
        "（灰底为非终结符，虚线框为 ε 规则，圆角框为词法单词，深灰框为语义动作标记）",
        pt_nodes,
        pt_root,
        render_pt_node,
        "fact_parse_tree",
    )
    write_utf8_lf(out_dir / "fact_parse_tree.svg", pt_svg)
    write_utf8_lf(out_dir / "fact_parse_tree.dot", pt_dot)

    # 2b. 电子版 AST 整图
    ast_list: list[dict[str, Any]] = data["ast"]
    ast_svg, ast_dot = render_ast_tree(ast_list, data["symtab"])
    write_utf8_lf(out_dir / "fact_ast.svg", ast_svg)
    write_utf8_lf(out_dir / "fact_ast.dot", ast_dot)

    # 2c. 电子版带注释分析树整图
    ann = data["annotated_tree"]
    ann_nodes = {n["id"]: n for n in ann["nodes"]}
    ann_root = next(n["id"] for n in ann["nodes"] if n["parent"] is None)
    attrs_by_node: dict[int, list[dict[str, Any]]] = defaultdict(list)
    for a in ann["attributes"]:
        attrs_by_node[a["node"]].append(a)

    def render_ann_node(n: dict[str, Any]) -> tuple[list[tuple[str, bool]], str, int]:
        base_lines, cls, rx = render_pt_node(n)
        mounted = attrs_by_node.get(n["id"], [])
        if mounted:
            lines = list(base_lines)
            for a in mounted:
                v = str(a["value"])
                if len(v) > 22:
                    v = v[:19] + "..."
                lines.append((f"{a['name']}={v}", True))
            return lines, "box-dark" if any(a["name"].startswith("patched.") for a in mounted) else cls, 4
        return base_lines, cls, rx

    ann_svg, ann_dot = render_horizontal_tree(
        "阶乘贯穿例（examples/fact.pl0）带注释分析树（Annotated Parse Tree）",
        f"由 pl0 dump --what=annotated_tree --profile=advanced 真实数据生成，"
        f"共 {len(ann_nodes)} 个树节点、挂载 {len(ann['attributes'])} 条属性实例",
        ann_nodes,
        ann_root,
        render_ann_node,
        "fact_annotated_tree",
    )
    write_utf8_lf(out_dir / "fact_annotated_tree.svg", ann_svg)
    write_utf8_lf(out_dir / "fact_annotated_tree.dot", ann_dot)

    # 2d. 电子版属性依赖图整图（严格 0 边穿节点）
    ag_attrs: list[dict[str, Any]] = data["attribute_graph"]["attributes"]
    ag_edges: list[dict[str, Any]] = data["attribute_graph"]["edges"]
    ag_svg, ag_dot = render_attribute_graph(
        ag_attrs,
        ag_edges,
        pt_list,
        "阶乘贯穿例（examples/fact.pl0）属性依赖与回填图（DAG）",
        "fact_attribute_graph",
        compact_for_print=False,
    )
    write_utf8_lf(out_dir / "fact_attribute_graph.svg", ag_svg)
    write_utf8_lf(out_dir / "fact_attribute_graph.dot", ag_dot)

    # 2e. 四元式基本块与控制流图 CFG（最长路径分层，严格 0 边穿块）
    cfg_svg, cfg_dot = render_cfg(data["quad"], data["symtab"])
    write_utf8_lf(out_dir / "fact_cfg.svg", cfg_svg)
    write_utf8_lf(out_dir / "fact_cfg.dot", cfg_dot)

    # 3. 纸质打印版 4 张局部子图（聚焦 fact 过程第 6 行 if 条件 k <= 1 与 then 分支 r := 1，确保单页 A4 <= 230mm 且 >= 6.0pt）
    if_pt_root = find_fact_if_parse_root(pt_list)
    if_pt_ids = collect_subtree_ids(pt_nodes, if_pt_root)
    # 找出 if 下的 ElseOpt 子节点，将其折叠为单行省略说明（保留完整的 Condition k <= 1 与 then 分支 r := 1）
    else_opt_id = next(
        c for c in pt_nodes[if_pt_root]["children"]
        if c in pt_nodes and pt_nodes[c].get("rule") == "ElseOpt"
    )
    else_opt_cnt = len(collect_subtree_ids(pt_nodes, else_opt_id))
    collapsed_else = {else_opt_id: f"ElseOpt（省略 else 分支 {else_opt_cnt} 节点，详见整图）"}
    shown_if_ids = (if_pt_ids - collect_subtree_ids(pt_nodes, else_opt_id)) | {else_opt_id}
    if_pt_sub = {nid: pt_nodes[nid] for nid in shown_if_ids}

    pt_if_svg = render_indented_tree_svg(
        "打印版局部图：fact 过程 if 条件（k <= 1）与 then 分支（r := 1）具体分析树",
        f"聚焦 examples/fact.pl0 第 6 行条件与 then 分支（展开 {len(shown_if_ids)} 节点，else 分支折合为 1 行，适配单页 A4）",
        if_pt_sub,
        if_pt_root,
        render_pt_node,
        collapsed_notes=collapsed_else,
        min_width=780,
    )
    write_utf8_lf(out_dir / "fact_parse_tree_if.svg", pt_if_svg)

    if_ast_root = find_fact_if_ast_root(ast_list)
    if_ast_ids = collect_subtree_ids({n["id"]: n for n in ast_list}, if_ast_root)
    ast_if_svg, _ = render_ast_tree(
        [n for n in ast_list if n["id"] in if_ast_ids],
        data["symtab"],
        root_id=if_ast_root,
        title="打印版局部图：fact 过程 if 语句抽象语法树（AST）",
        subtitle_prefix="聚焦 examples/fact.pl0 第 6–7 行 if 语句子树",
        dot_name="fact_ast_if",
    )
    write_utf8_lf(out_dir / "fact_ast_if.svg", ast_if_svg)

    if_ann_attr_count = sum(
        len(attrs_by_node.get(nid, []))
        for nid in shown_if_ids
        if nid != else_opt_id
    )
    ann_if_svg = render_indented_tree_svg(
        "打印版局部图：fact 过程 if 条件（k <= 1）与 then 分支（r := 1）带注释分析树",
        f"展开 {len(shown_if_ids)} 节点、挂载 {if_ann_attr_count} 条属性（else 分支折合为 1 行，适配单页 A4）",
        {nid: ann_nodes[nid] for nid in shown_if_ids},
        if_pt_root,
        render_ann_node,
        collapsed_notes=collapsed_else,
        min_width=780,
    )
    write_utf8_lf(out_dir / "fact_annotated_tree_if.svg", ann_if_svg)

    # 聚焦 fact 过程 if 语句的回填与条件控制流子图（取 if 子树中参与回填或与回填直接相连的连通分量，确保打印清晰 >= 6pt）
    if_attr_ids = {a["id"] for a in ag_attrs if a["node"] in if_pt_ids}
    seed_ids: set[int] = set()
    for e in ag_edges:
        if e["is_backpatch"] and (e["from"] in if_attr_ids or e["to"] in if_attr_ids):
            seed_ids.add(e["from"])
            seed_ids.add(e["to"])
    focus_ids = set(seed_ids)
    for e in ag_edges:
        if e["from"] in seed_ids or e["to"] in seed_ids:
            if e["from"] in if_attr_ids:
                focus_ids.add(e["from"])
            if e["to"] in if_attr_ids:
                focus_ids.add(e["to"])
    if_ag_attrs = [a for a in ag_attrs if a["id"] in focus_ids]
    if_ag_edges = [e for e in ag_edges if e["from"] in focus_ids and e["to"] in focus_ids]
    ag_if_svg, _ = render_attribute_graph(
        if_ag_attrs,
        if_ag_edges,
        pt_list,
        "打印版局部图：fact 过程 if 语句控制流回填属性依赖子图",
        "fact_attribute_graph_if",
        compact_for_print=True,
    )
    write_utf8_lf(out_dir / "fact_attribute_graph_if.svg", ag_if_svg)

    # 4. 系统总体架构图与端到端运行流程图
    write_utf8_lf(out_dir / "architecture.svg", render_architecture_svg())
    write_utf8_lf(out_dir / "runtime_flow.svg", render_runtime_flow_svg())

    # 5. 动态生成 README.md（零硬编码节点/边数，明确区分纵向单页、横向页面与电子版查阅）
    railroad_svgs = sorted(p.name for p in railroad_dir.glob("*.svg"))
    railroad_rule_count = len(railroad_svgs) - (1 if "overview.svg" in railroad_svgs else 0)
    bp_total = sum(1 for e in ag_edges if e["is_backpatch"])
    bp_if = sum(1 for e in if_ag_edges if e["is_backpatch"])
    cfg_func_count = len(data["quad"])

    readme = [
        "# 报告自动生成插图目录（`docs/report/figures`）",
        "",
        "本目录全部矢量图均由程序自动生成（独创点⑫，零手工截图、零外部依赖、黑白打印可读、逐字节确定性），重新生成命令：",
        "",
        "```sh",
        "python3 tools/report/figures.py --pl0 <pl0 可执行文件路径> --out docs/report/figures",
        "```",
        "",
        "> **排版使用说明**：",
        "> - **纵向单页 A4 直接插图**（正文宽 160 mm 下页高 ≤ 230 mm 且等效字号 ≥ 6.0 pt）：全部单张语法图（`railroad/<规则名>.svg`）及 4 张 `fact_*_if.svg` 局部子图；",
        "> - **横向页面排版**（建议在 Word/PDF 中使用横向页面，等效字号 ≥ 6 pt）：`architecture.svg`、`runtime_flow.svg`、`fact_cfg.svg`；",
        "> - **仅供电子版放大查阅**：`railroad/overview.svg`（核心构型总览，纸质打印版请使用单张语法图）以及 4 张 `fact_*.svg` 完整整图。",
        "",
        "## 一、系统设计与控制流图（建议横向页面排版）",
        "",
        "| 文件 | 内容说明与排版建议 | 对应章节 | 来源 |",
        "|---|---|---|---|",
        "| [architecture.svg](architecture.svg) | PL/0 Lens 系统总体架构图（建议在 Word/PDF 中横向页面排版，等效字号 ≥ 6 pt） | 第 3 章 系统设计 | `tools/report/figures.py` |",
        "| [runtime_flow.svg](runtime_flow.svg) | 端到端编译与运行流程图（建议在 Word/PDF 中横向页面排版，等效字号 ≥ 6 pt） | 第 3 章 系统设计 | `tools/report/figures.py` |",
        f"| [fact_cfg.svg](fact_cfg.svg)（[.dot](fact_cfg.dot)） | 阶乘贯穿例（`examples/fact.pl0`）{cfg_func_count} 个函数（`demo`、`fact`）四元式基本块与控制流图（建议在 Word/PDF 中横向页面排版，等效字号 ≥ 6 pt） | 第 7、8 章 中间代码与优化 | `pl0 dump --what=quad,symtab` |",
        "",
        "## 二、严格 PL/0 文法 EBNF 铁路图",
        "",
        "| 文件 | 内容说明与排版建议 | 对应章节 | 来源 |",
        "|---|---|---|---|",
        f"| [railroad/index.md](railroad/index.md) 及 `railroad/<规则名>.svg`（{railroad_rule_count} 张） | 全部 {railroad_rule_count} 个非终结符独立 EBNF 铁路图（纵向 A4 160 mm 宽等效字号均 ≥ 8.21 pt，适合纸质打印版直接插图） | 第 2 章 语言定义、第 5 章 语法分析 | `pl0 grammar --railroad` |",
        "| [railroad/overview.svg](railroad/overview.svg) | 核心构型合并总览图（**仅供电子版总览查阅，纸质打印版请使用单张语法图**） | 第 2、5 章（电子版） | `pl0 grammar --railroad` |",
        "",
        "## 三、阶乘贯穿例纸质打印版局部插图（单页 A4 直接打印）",
        "",
        "| 文件 | 内容说明（数据实时取自本次 `pl0 dump`） | 对应章节 |",
        "|---|---|---|",
        f"| [fact_parse_tree_if.svg](fact_parse_tree_if.svg) | `fact` 过程第 6 行 `if` 条件（`k <= 1`）与 `then` 分支（`r := 1`）具体分析树（展开 {len(shown_if_ids)} 节点，单页 A4 可打印） | 第 5 章 语法分析 |",
        f"| [fact_ast_if.svg](fact_ast_if.svg) | `fact` 过程第 6–7 行 `if` 语句抽象语法树局部图（{len(if_ast_ids)} 个语义节点，单页 A4 可打印） | 第 5、6 章 语法与语义 |",
        f"| [fact_annotated_tree_if.svg](fact_annotated_tree_if.svg) | `fact` 过程第 6 行 `if` 条件与 `then` 分支带注释分析树（展开 {len(shown_if_ids)} 节点，挂载 {if_ann_attr_count} 条属性，单页 A4 可打印） | 第 6 章 语义分析与属性文法 |",
        f"| [fact_attribute_graph_if.svg](fact_attribute_graph_if.svg) | `fact` 过程 `if` 语句控制流回填属性依赖子图（{len(if_ag_attrs)} 属性、{len(if_ag_edges)} 边，含 {bp_if} 条回填边，单页 A4 可打印） | 第 6、7 章 属性文法与回填 |",
        "",
        "## 四、阶乘贯穿例电子版完整全图（含对应 `.dot` 源码，仅供电子版查阅）",
        "",
        "| 文件 | 内容说明（数据实时取自本次 `pl0 dump`） | 对应章节 |",
        "|---|---|---|",
        f"| [fact_parse_tree.svg](fact_parse_tree.svg)（[.dot](fact_parse_tree.dot)） | 完整具体分析树（{len(pt_nodes)} 个节点） | 第 5 章 语法分析 |",
        f"| [fact_ast.svg](fact_ast.svg)（[.dot](fact_ast.dot)） | 完整抽象语法树 AST（{len(ast_list)} 个节点，含 SymId 绑定） | 第 5、6 章 语法与语义 |",
        f"| [fact_annotated_tree.svg](fact_annotated_tree.svg)（[.dot](fact_annotated_tree.dot)） | 完整带注释分析树（{len(ann_nodes)} 节点，挂载 {len(ann['attributes'])} 条属性） | 第 6 章 语义分析与属性文法 |",
        f"| [fact_attribute_graph.svg](fact_attribute_graph.svg)（[.dot](fact_attribute_graph.dot)） | 完整属性依赖与回填 DAG（{len(ag_attrs)} 属性、{len(ag_edges)} 边，含 {bp_total} 条回填边，孤立属性分列于附注区） | 第 6、7 章 属性文法与回填 |",
        "",
    ]
    write_utf8_lf(out_dir / "README.md", "\n".join(readme))


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="生成课程设计报告全部矢量 SVG/DOT 插图")
    parser.add_argument("--pl0", required=True, help="pl0 可执行文件路径")
    parser.add_argument(
        "--out",
        default="docs/report/figures",
        help="输出目录（默认：docs/report/figures）",
    )
    args = parser.parse_args(argv)

    repo_root = Path(__file__).resolve().parents[2]
    pl0_bin = Path(args.pl0).resolve()
    if not pl0_bin.is_file():
        print(f"错误：找不到 pl0 可执行文件：{pl0_bin}", file=sys.stderr)
        return 1

    out_dir = Path(args.out)
    if not out_dir.is_absolute():
        out_dir = (Path.cwd() / out_dir).resolve()

    generate_all(pl0_bin, repo_root, out_dir)
    svg_count = len(list(out_dir.rglob("*.svg")))
    dot_count = len(list(out_dir.rglob("*.dot")))
    print(f"已生成 {svg_count} 张 SVG 与 {dot_count} 个 DOT 文件至 {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
