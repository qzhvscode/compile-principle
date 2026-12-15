#!/usr/bin/env python3
"""报告插图自动生成器（纯 Python 标准库，零外部依赖、零网络依赖）。

用法：
    python tools/report/figures.py --pl0 <pl0 可执行文件路径> [--out docs/report/figures]

生成内容：
  1. railroad/*.svg（含 overview.svg 与 index.md）：调用 `pl0 grammar --railroad` 生成；
  2. 阶乘贯穿例（examples/fact.pl0）5 张编译器内部视图（同步导出 .svg 与 .dot）：
     - fact_parse_tree.{svg,dot}      具体分析树
     - fact_ast.{svg,dot}             抽象语法树（AST）
     - fact_annotated_tree.{svg,dot}  带注释分析树
     - fact_attribute_graph.{svg,dot} 属性依赖与回填图（DAG）
     - fact_cfg.{svg,dot}             四元式基本块与控制流图（CFG）
  3. 系统总体架构图与运行流程图：
     - architecture.svg               系统总体架构图
     - runtime_flow.svg               编译器端到端运行流程图（含 basic/advanced 与 PL/0/C- 双管线）
  4. README.md                        插图清单、对应章节与复现命令说明
"""

from __future__ import annotations

import argparse
from collections import defaultdict, deque
import json
from pathlib import Path
import subprocess
import sys
from typing import Any
from xml.sax.saxutils import escape as _xml_escape

SANS_FONT = "'Noto Sans CJK SC', 'Microsoft YaHei', 'PingFang SC', 'SimHei', sans-serif"
MONO_FONT = "'JetBrains Mono', 'Consolas', 'Noto Sans Mono CJK SC', 'Courier New', monospace"

# 与 include/pl0/quad.hpp 中 QOp 枚举顺序严格一致（0..29）
QOP_NAMES: tuple[str, ...] = (
    "+", "-", "*", "/", "%", "neg", "odd", ":=",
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


def svg_header(width: int, height: int, extra_css: str = "") -> list[str]:
    """统一黑白打印友好的 SVG 头部与样式定义。"""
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
        (
            '    <marker id="arrow-open" viewBox="0 0 10 10" refX="9" refY="5" '
            'markerWidth="7" markerHeight="7" orient="auto-start-reverse">'
        ),
        '      <path d="M 1 1.5 L 9 5 L 1 8.5" fill="none" stroke="#111111" stroke-width="1.5"/>',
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
        "    .edge { fill: none; stroke: #111111; stroke-width: 1.4; }",
        "    .edge-muted { fill: none; stroke: #555555; stroke-width: 1.2; }",
        "    .edge-bp { fill: none; stroke: #111111; stroke-width: 1.8; stroke-dasharray: 6,3; }",
        "    .divider { stroke: #9ca3af; stroke-width: 1; }",
        extra_css,
        "  </style>",
        f'  <rect class="bg" x="0" y="0" width="{width}" height="{height}"/>',
    ]


# ============================================================================
# 1. 通用横向 Tidy 层次树渲染器（用于 Parse Tree 与 Annotated Tree，保证 0 重叠）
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
    # 预计算每个节点的标签行、盒宽高与样式类别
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

    # 每列（每个 depth）取该列最大盒宽，保证列对齐清爽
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

    # 自底向上分配每个子树的垂直区间，父节点居中于子节点区间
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
        # 确保父节点自身高度不越界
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

    # 先画边，再画节点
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

    # 同步生成 DOT
    dot_lines = [
        f"digraph {dot_graph_name} {{",
        '  rankdir=LR;',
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


# ============================================================================
# 2. 自顶向下 Tidy 树渲染器（用于 AST：49 个节点，自顶向下经典排版）
# ============================================================================

def render_ast_tree(ast_nodes: list[dict[str, Any]], symtab: list[dict[str, Any]]) -> tuple[str, str]:
    """为 examples/fact.pl0 生成自顶向下不重叠 AST SVG 与 DOT。"""
    sym_names = {s["id"]: s["name"] for s in symtab}
    nodes_by_id = {n["id"]: n for n in ast_nodes}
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

        w = max(60, max(est_width(t, mono=m, font_size=11) for t, m in lines) + 18)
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

    # 按深度计算行高
    row_h: dict[int, int] = defaultdict(int)
    for nid, d in depth_of.items():
        row_h[d] = max(row_h[d], info[nid]["h"])

    pad_x = 28
    header_h = 66
    v_gap = 34
    h_gap = 14

    row_y: dict[int, int] = {}
    cur_y = header_h
    for d in sorted(row_h.keys()):
        row_y[d] = cur_y
        cur_y += row_h[d] + v_gap
    total_h = cur_y - v_gap + 28

    # 自底向上分配水平区间（叶子依次排开，父节点居中于子节点中心，绝不重叠）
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
    total_w = max(840, cursor_x - h_gap + pad_x)

    svg = svg_header(total_w, total_h)
    svg.append(
        f'  <text class="fig-title" x="{pad_x}" y="28">'
        "阶乘贯穿例（examples/fact.pl0）抽象语法树（AST）</text>"
    )
    svg.append(
        f'  <text class="fig-sub" x="{pad_x}" y="47">'
        f"由 pl0 dump --what=ast --profile=advanced 真实数据生成，共 {len(ast_nodes)} 个语义节点"
        "（灰底方框为内部语法构型，白底圆角框为符号/字面量叶子，括号内为 SymId）</text>"
    )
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
        "digraph fact_ast {",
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
# 3. 属性依赖与回填 DAG 分层布局渲染器（fact_attribute_graph）
# ============================================================================

def render_attribute_graph(
    attr_graph: dict[str, Any],
    parse_nodes: list[dict[str, Any]],
) -> tuple[str, str]:
    """为 attribute_graph 生成分层拓扑 DAG SVG 与 DOT（区分普通依赖边与回填边）。"""
    attrs: list[dict[str, Any]] = attr_graph["attributes"]
    edges: list[dict[str, Any]] = attr_graph["edges"]
    parse_by_id = {n["id"]: n for n in parse_nodes}

    attr_by_id = {a["id"]: a for a in attrs}
    outgoing: dict[int, list[dict[str, Any]]] = defaultdict(list)
    incoming: dict[int, list[dict[str, Any]]] = defaultdict(list)
    for e in edges:
        outgoing[e["from"]].append(e)
        incoming[e["to"]].append(e)

    # 按最长路径深度分层（属性 id 满足 from < to，天然拓扑序）
    layer: dict[int, int] = {}
    for a in attrs:
        aid = a["id"]
        if not incoming[aid]:
            layer[aid] = 0
        else:
            layer[aid] = max(layer[e["from"]] + 1 for e in incoming[aid])

    # 按层分组；为避免第 0 层过长，将无入边也无出边的孤立属性归入右侧附注列或按主连通分量排序
    layers_map: dict[int, list[int]] = defaultdict(list)
    for a in attrs:
        layers_map[layer[a["id"]]].append(a["id"])

    # 同层简单 barycenter 排序（减少边交叉，完全确定性）
    order_in_layer: dict[int, int] = {}
    for lv in sorted(layers_map.keys()):
        if lv == 0:
            # 优先把参与回填/多边依赖的节点放在一起，次序按 id 稳定排序
            layers_map[lv].sort(key=lambda aid: (0 if outgoing[aid] else 1, aid))
        else:
            def bary(aid: int) -> tuple[float, int]:
                preds = [order_in_layer[e["from"]] for e in incoming[aid]]
                return (sum(preds) / len(preds) if preds else 0.0, aid)
            layers_map[lv].sort(key=bary)
        for idx, aid in enumerate(layers_map[lv]):
            order_in_layer[aid] = idx

    # 准备每个属性节点文本
    node_meta: dict[int, dict[str, Any]] = {}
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
        if len(val_str) > 26:
            val_str = val_str[:23] + "..."
        line2 = f"= {val_str}"
        w = max(116, max(est_width(line1, mono=True, font_size=10), est_width(line2, mono=True, font_size=10)) + 16)
        is_patched = a["name"].startswith("patched.") or any(e["is_backpatch"] for e in incoming[aid])
        node_meta[aid] = {
            "line1": line1,
            "line2": line2,
            "w": w,
            "h": 38,
            "is_patched": is_patched,
        }

    # 将层 0 拆为最多 2 列网格以免整图过高，或者统一按列自左向右排（每列放一层，层 0 若超过 30 个分多子列）
    pad_x = 24
    header_h = 74
    v_gap = 10
    col_gap = 46

    # 对超长层（> 32 节点）按子列折行，其余层单列
    max_per_col = 32
    pos: dict[int, tuple[int, int]] = {}  # aid -> (x, y) 左上角
    cur_x = pad_x
    max_bottom = header_h

    for lv in sorted(layers_map.keys()):
        aids = layers_map[lv]
        # 按 max_per_col 分块
        chunks = [aids[i : i + max_per_col] for i in range(0, len(aids), max_per_col)]
        for chunk in chunks:
            cw = max(node_meta[aid]["w"] for aid in chunk)
            cur_y = header_h
            for aid in chunk:
                pos[aid] = (cur_x, cur_y)
                cur_y += node_meta[aid]["h"] + v_gap
            max_bottom = max(max_bottom, cur_y)
            cur_x += cw + (18 if len(chunks) > 1 else col_gap)
        if len(chunks) > 1:
            cur_x += col_gap - 18

    total_w = max(920, cur_x - col_gap + pad_x)
    total_h = max_bottom + 24

    bp_count = sum(1 for e in edges if e["is_backpatch"])
    svg = svg_header(total_w, total_h)
    svg.append(
        f'  <text class="fig-title" x="{pad_x}" y="28">'
        "阶乘贯穿例（examples/fact.pl0）属性依赖图与回填关系（DAG）</text>"
    )
    svg.append(
        f'  <text class="fig-sub" x="{pad_x}" y="47">'
        f"共 {len(attrs)} 个属性实例、{len(edges)} 条依赖边（其中 {bp_count} 条为回填边，虚线加粗标示；"
        "灰底方框为回填后属性实例，横轴按拓扑深度分层）</text>"
    )
    # 图例
    svg.append(f'  <line class="edge-muted" x1="{pad_x}" y1="62" x2="{pad_x + 28}" y2="62" marker-end="url(#arrow)"/>')
    svg.append(f'  <text class="small" x="{pad_x + 34}" y="66">属性依赖边</text>')
    svg.append(f'  <line class="edge-bp" x1="{pad_x + 115}" y1="62" x2="{pad_x + 143}" y2="62" marker-end="url(#arrow)"/>')
    svg.append(f'  <text class="small" x="{pad_x + 149}" y="66">回填边（is_backpatch=true）</text>')
    svg.append(f'  <line class="divider" x1="{pad_x}" y1="70" x2="{total_w - pad_x}" y2="70"/>')

    # 先画普通依赖边，再画回填边
    svg.append('  <g class="edges-normal">')
    for e in edges:
        if e["is_backpatch"]:
            continue
        u, v = e["from"], e["to"]
        x1 = pos[u][0] + node_meta[u]["w"]
        y1 = pos[u][1] + node_meta[u]["h"] // 2
        x2 = pos[v][0]
        y2 = pos[v][1] + node_meta[v]["h"] // 2
        mx = (x1 + x2) // 2
        svg.append(
            f'    <path class="edge-muted" d="M {x1} {y1} C {mx} {y1}, {mx} {y2}, {x2} {y2}" '
            'marker-end="url(#arrow)"/>'
        )
    svg.append("  </g>")

    svg.append('  <g class="edges-backpatch">')
    for e in edges:
        if not e["is_backpatch"]:
            continue
        u, v = e["from"], e["to"]
        x1 = pos[u][0] + node_meta[u]["w"]
        y1 = pos[u][1] + node_meta[u]["h"] // 2
        x2 = pos[v][0]
        y2 = pos[v][1] + node_meta[v]["h"] // 2
        mx = (x1 + x2) // 2
        svg.append(
            f'    <path class="edge-bp" d="M {x1} {y1} C {mx} {y1}, {mx} {y2}, {x2} {y2}" '
            'marker-end="url(#arrow)"/>'
        )
    svg.append("  </g>")

    svg.append('  <g class="nodes">')
    for a in attrs:
        aid = a["id"]
        x, y = pos[aid]
        nm = node_meta[aid]
        cls = "box-dark" if nm["is_patched"] else "box"
        svg.append(
            f'    <rect class="{cls}" x="{x}" y="{y}" width="{nm["w"]}" height="{nm["h"]}" rx="4" ry="4"/>'
        )
        svg.append(f'    <text class="mono-b" x="{x + 8}" y="{y + 15}">{xml_esc(nm["line1"])}</text>')
        svg.append(f'    <text class="mono" x="{x + 8}" y="{y + 30}">{xml_esc(nm["line2"])}</text>')
    svg.append("  </g>")
    svg.append("</svg>")

    dot = [
        "digraph fact_attribute_graph {",
        "  rankdir=LR;",
        '  node [shape=box, fontname="JetBrains Mono"];',
    ]
    for a in attrs:
        aid = a["id"]
        nm = node_meta[aid]
        style = ', style="filled", fillcolor="#e5e7eb"' if nm["is_patched"] else ""
        dot.append(f'  attr{aid} [label="{dot_esc(nm["line1"] + chr(10) + nm["line2"])}"{style}];')
    for e in edges:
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
# 4. 四元式基本块与控制流图（CFG）构建与渲染（fact_cfg）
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
    """按教科书首领算法划分基本块并提取控制流边。"""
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
    for blk in blocks:
        bid = blk["id"]
        last_q = code[blk["end"]]
        op = last_q["op"]
        if op == UNCOND_JUMP_OP:
            tgt = last_q["res"]["value"]
            if tgt in idx_to_block:
                edges.append((bid, idx_to_block[tgt], "jmp"))
        elif op in COND_JUMP_OPS:
            tgt = last_q["res"]["value"]
            if tgt in idx_to_block:
                edges.append((bid, idx_to_block[tgt], "T"))
            if bid + 1 < len(blocks):
                edges.append((bid, bid + 1, "F"))
        elif op != RET_OP:
            if bid + 1 < len(blocks):
                edges.append((bid, bid + 1, ""))

    # BFS 分配拓扑层次（用于分列排布，避免交错）
    level: dict[int, int] = {0: 0} if blocks else {}
    q_bfs: deque[int] = deque([0] if blocks else [])
    adj: dict[int, list[int]] = defaultdict(list)
    for u, v, _ in edges:
        adj[u].append(v)
    while q_bfs:
        u = q_bfs.popleft()
        for v in adj[u]:
            if v not in level:
                level[v] = level[u] + 1
                q_bfs.append(v)
    for blk in blocks:
        level.setdefault(blk["id"], blk["id"])

    proc_id = func["proc"]
    proc_name = sym_names.get(proc_id, f"proc{proc_id}")
    return {
        "proc": proc_id,
        "name": proc_name,
        "level": func["level"],
        "blocks": blocks,
        "edges": edges,
        "bfs_level": level,
    }


def render_cfg(quads: list[dict[str, Any]], symtab: list[dict[str, Any]]) -> tuple[str, str]:
    """并排渲染主程序与过程 fact 的四元式基本块与 CFG（SVG + DOT）。"""
    sym_names = {s["id"]: s["name"] for s in symtab}
    cfgs = [build_function_cfg(fn, sym_names) for fn in quads]

    pad_x = 24
    header_h = 68
    panel_gap = 36
    row_gap = 44
    col_gap = 28

    panel_layouts: list[dict[str, Any]] = []
    cur_panel_x = pad_x
    max_panel_h = 0

    for cfg in cfgs:
        # 测量每个块宽高
        blk_size: dict[int, tuple[int, int]] = {}
        for blk in cfg["blocks"]:
            header_txt = f"B{blk['id']}  [{blk['start']}..{blk['end']}]"
            max_tw = est_width(header_txt, mono=True, font_size=11)
            for ln in blk["lines"]:
                max_tw = max(max_tw, est_width(ln, mono=True, font_size=11))
            bw = max(180, max_tw + 22)
            bh = 26 + len(blk["lines"]) * 16 + 8
            blk_size[blk["id"]] = (bw, bh)

        # 按 BFS 层分行排列
        rows: dict[int, list[int]] = defaultdict(list)
        for blk in cfg["blocks"]:
            rows[cfg["bfs_level"][blk["id"]]].append(blk["id"])

        row_widths: dict[int, int] = {}
        row_heights: dict[int, int] = {}
        for r, bids in sorted(rows.items()):
            row_widths[r] = sum(blk_size[b][0] for b in bids) + col_gap * max(0, len(bids) - 1)
            row_heights[r] = max(blk_size[b][1] for b in bids)

        inner_w = max(row_widths.values(), default=240)
        panel_w = inner_w + 48  # 左右留出通道给跨行边
        panel_x = cur_panel_x

        blk_pos: dict[int, tuple[int, int, int, int]] = {}
        cur_y = header_h + 38
        for r in sorted(rows.keys()):
            bids = rows[r]
            rw = row_widths[r]
            bx = panel_x + (panel_w - rw) // 2
            for b in bids:
                bw, bh = blk_size[b]
                blk_pos[b] = (bx, cur_y, bw, bh)
                bx += bw + col_gap
            cur_y += row_heights[r] + row_gap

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
        "由 pl0 dump --what=quad,symtab --profile=advanced 真实四元式按首领算法自动划分"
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
        blk_pos = pl["blk_pos"]
        for u, v, lbl in cfg["edges"]:
            ux, uy, uw, uh = blk_pos[u]
            vx, vy, vw, vh = blk_pos[v]
            x1 = ux + uw // 2
            y1 = uy + uh
            x2 = vx + vw // 2
            y2 = vy
            if y2 > y1:
                my = (y1 + y2) // 2
                # 若两个不同父块指向同一汇合块，稍微偏移落点避免重叠
                path_d = f"M {x1} {y1} C {x1} {my}, {x2} {my}, {x2} {y2 - 2}"
                lx = (x1 + x2) // 2 + (8 if x2 >= x1 else -18)
                ly = my - 4
            else:
                # 回边走外侧通道
                side_x = px + pw - 12
                path_d = f"M {ux + uw} {uy + uh // 2} L {side_x} {uy + uh // 2} L {side_x} {vy + vh // 2} L {vx + vw + 2} {vy + vh // 2}"
                lx = side_x - 16
                ly = (uy + vy) // 2
            svg.append(f'    <path class="edge" d="{path_d}" marker-end="url(#arrow)"/>')
            if lbl:
                svg.append(f'    <text class="edge-label" x="{lx}" y="{ly}">{xml_esc(lbl)}</text>')

        # 绘制基本块盒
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

    # 同步生成 DOT
    dot = [
        "digraph fact_cfg {",
        "  rankdir=TB;",
        '  node [shape=record, fontname="JetBrains Mono"];',
    ]
    for cfg in cfgs:
        pfx = f"f{cfg['proc']}"
        dot.append(f'  subgraph cluster_{pfx} {{')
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
    """由结构化模块定义程序生成系统总体架构图（纯 SVG，黑白打印清晰）。"""
    width = 1120
    height = 700
    svg = svg_header(width, height)

    svg.append('  <text class="fig-title" x="28" y="32">PL/0 Lens 系统总体架构图</text>')
    svg.append(
        '  <text class="fig-sub" x="28" y="52">'
        "多前端共享规范事件流与溯源 DAG · 统一四元式 IR · 五趟优化 · 多目标后端与教学验证工具链</text>"
    )
    svg.append('  <line class="divider" x1="28" y1="62" x2="1092" y2="62"/>')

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
            ty += 14

    # 第 1 层：多源语言前端（A 侧）
    draw_group(28, 78, 1064, 126, "1. 前端层：PL/0 严格四引擎 + C- 前端 + 增量/对照（A 侧）")
    draw_card(44, 110, 240, 82, "PL/0 词法分析器（src/lex）", ["手写 DFA + 名字表（单遍扫描）", "正规式→NFA→最小 DFA 等价判定", "表驱动 DfaLexer 差分验证"])
    draw_card(300, 110, 270, 82, "PL/0 四引擎语法分析（src/parse）", ["① 递归下降 rd（默认）  ② LL(1)", "③ SLR(1)   ④ 算符优先 opg", "内嵌严格文法 + 覆盖率 + 代价最小修复"])
    draw_card(586, 110, 236, 82, "C- 独立前端（src/cminus）", ["独立手写 DFA（含跨行块注释）", "29 条 BNF 改写与 62 候选全覆盖", "错误同步恢复与统一诊断"])
    draw_card(838, 110, 238, 82, "增量分析与对照（Q2 / Q7）", ["src/incremental 行级词法/语句级语法", "tools/flexbison Flex+Bison 对照", "src/fuzz 随机程序生成与变异对拍"])

    # 第 2 层：公共核心契约总线
    draw_card(
        28, 226, 1064, 54,
        "2. 公共核心契约与溯源总线（include/pl0/ · src/explain/prov_registry）",
        ["统一规范事件流 Event（Enter/Exit/Token/Action/Error） · 统一诊断 DiagSink（E1xxx–E4xxx） · 全链路溯源有向无环图 ProvRegistry（Source→Token→Parse→Symbol→Quad→Opt→PCode→Run）"],
        dark=True,
    )

    # 第 3 层：中端（B 侧）与优化（C 侧）
    draw_group(28, 302, 520, 152, "3. 中端层：语义、中间代码与多视图（B 侧）")
    draw_card(44, 334, 238, 108, "语义分析与符号表（src/sema）", ["分层作用域栈与引用层差计算", "说明—引用对照表（xref）", "PL/0 静态检查（S01–S12）", "C- 符号表与类型检查（E3001–E3012）"])
    draw_card(296, 334, 236, 108, "四元式翻译与多形态（src/ir）", ["自顶向下翻译器 + 拉链回填账本", "自底向上 M/N 归约回填对拍", "三元式 / 间接三元式 / 逆波兰式", "共享扩展四元式（数组/指针/返回值）"])

    draw_group(572, 302, 520, 152, "4. 优化与验证层（C 侧）")
    draw_card(588, 334, 240, 108, "四元式优化器（src/opt，-O1/-O2）", ["基本块划分与 DAG 局部优化", "活跃变量分析与死代码清理", "必经结点、自然循环与代码外提", "强度削弱与归纳变量删除（32位回绕）"])
    draw_card(842, 334, 234, 108, "参考解释器与差分验证（oracle/）", ["独立 Python PL/0 参考解释器", "三方差分：Oracle vs -O0/-O1/-O2", "优化收益实测表（144 程序/275 组）", "C- / 扩展四元式保守跳过保护"])

    # 第 4 层：后端（D 侧）与工具体验（全组）
    draw_group(28, 476, 520, 134, "5. 目标代码生成与执行层（D 侧）")
    draw_card(44, 508, 156, 88, "P-code 生成与 VM", ["src/backend · src/vm", "大纲 10 指令 + 3 扩展", "可逆调试与执行轨迹"])
    draw_card(212, 508, 156, 88, "WebAssembly 后端", ["src/wasm/emit_wasm", "λ 提升处理非局部访问", "Node / 浏览器实跑"])
    draw_card(380, 508, 152, 88, "LLVM IR 与 DAP", ["src/llvm/emit_llvm", "dap/ 调试适配器", "离线交互演示面板"])

    draw_group(572, 476, 520, 134, "6. 教学讲解、自测与开发体验层（A / B / D）")
    draw_card(588, 508, 156, 88, "讲解与视图导出", ["src/explain · pipeline", "按源码位置全链路溯源", "分析树/AST/属性图"])
    draw_card(756, 508, 156, 88, "自测与手算核对", ["src/quiz · handcheck", "11 题型确定性出题", "9 类手算核对插件"])
    draw_card(924, 508, 152, 88, "格式化与 LSP", ["src/format · src/lsp", "无损源码格式化", "零依赖 LSP + VS Code"])

    # 底部统一 CLI 入口条
    draw_card(
        28, 630, 1064, 48,
        "统一命令行与测试回归底座（pl0 CLI · CTest 16 项 · GitHub Actions 5 平台 CI：Linux GCC / Clang+ASan / Flex+Bison / Windows MSVC / MinGW）",
        ["run · build · exec · trace · dump · explain · quiz · check · grammar · dfa · coverage · fix · fuzz · fmt · lsp · debug · session"],
        dark=True,
    )

    # 层间主数据流箭头
    arrows = [
        (280, 204, 280, 226),
        (560, 204, 560, 226),
        (840, 204, 840, 226),
        (288, 280, 288, 302),
        (548, 378, 572, 378),  # 中端 -> 优化
        (288, 454, 288, 476),  # 中端 -> 后端（-O0）
        (690, 454, 430, 476),  # 优化 -> 后端（-O1/-O2）
        (832, 454, 832, 476),  # 优化/验证 -> 工具讲解
        (548, 420, 588, 476),  # 中端多视图 -> 工具讲解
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
    """由结构化步骤生成编译器端到端运行流程图（含 basic/advanced 两档与 PL/0/C- 双管线）。"""
    width = 1120
    height = 760
    svg = svg_header(width, height)

    svg.append('  <text class="fig-title" x="28" y="32">PL/0 Lens 端到端编译与运行流程图</text>')
    svg.append(
        '  <text class="fig-sub" x="28" y="52">'
        "展示 PL/0 与 C- 两条源语言管线的汇合点、basic / advanced 两档视图分流，以及 -O0/-O1/-O2 与多目标执行路径</text>"
    )
    svg.append('  <line class="divider" x1="28" y1="62" x2="1092" y2="62"/>')

    def box(x: int, y: int, w: int, h: int, title: str, sub: str = "", cls: str = "box", rx: int = 5) -> None:
        svg.append(f'  <rect class="{cls}" x="{x}" y="{y}" width="{w}" height="{h}" rx="{rx}" ry="{rx}"/>')
        if sub:
            sub_lines = sub.splitlines()
            svg.append(f'  <text class="label-b" x="{x + w // 2}" y="{y + 19}" text-anchor="middle">{xml_esc(title)}</text>')
            ty = y + 36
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

    def arrow(d: str, lbl: str = "", lx: int = 0, ly: int = 0, dashed: bool = False) -> None:
        cls = "edge-bp" if dashed else "edge"
        svg.append(f'  <path class="{cls}" d="{d}" marker-end="url(#arrow)"/>')
        if lbl:
            svg.append(f'  <text class="edge-label" x="{lx}" y="{ly}">{xml_esc(lbl)}</text>')

    # 1. 输入与语言分发
    box(410, 78, 300, 44, "源码输入（.pl0 / .cm）与 CLI 参数", "pl0 run / build / dump / explain / quiz / check", "box-dark", 22)
    diamond(560, 174, 118, 34, "源语言判定", "扩展名或 --lang=pl0|cminus")
    arrow("M 560 122 L 560 138")

    # 2. 左路 PL/0 前端与中端
    svg.append('  <rect class="box-dash" x="34" y="228" width="510" height="196" rx="6" ry="6"/>')
    svg.append('  <text class="sec-title" x="48" y="250">PL/0 管线（compile_source）</text>')
    box(54, 264, 224, 48, "PL/0 手写 DFA + 四引擎解析", "默认 rd，可选 ll1 / slr / opg / strict")
    box(300, 264, 226, 48, "规范事件流与语义翻译", "EventSink → 分层符号表/xref + 四元式 + 回填")
    box(54, 344, 224, 62, "basic 档位产物", "events / symtab / xref / quad / prov\nparse_tree / ast · 三种 IR · 8 基础题型")
    box(300, 344, 226, 62, "advanced 档位附加", "自底向上对拍 · reductions · annotated\nattribute_graph · explain · 3 高级题型", "box-tint")

    # 3. 右路 C- 前端与中端
    svg.append('  <rect class="box-dash" x="576" y="228" width="510" height="196" rx="6" ry="6"/>')
    svg.append('  <text class="sec-title" x="590" y="250">C- 管线（compile_cminus）</text>')
    box(596, 264, 226, 48, "C- 独立词法 + 递归下降", "29 条改写 BNF + 跨行注释 + 错误恢复")
    box(844, 264, 226, 48, "C- 语义检查与延迟取值翻译", "E3001–E3012 + input()/output() + 扩展四元式")
    box(596, 344, 474, 62, "C- 共享产物与讲解入口", "复用统一 Module（RetVal / LoadIdx / StoreIdx / AddrOf / LoadInd / StoreInd）\n支持 pl0 run / build / trace / dump / explain_cminus_at --at", "box-tint")

    # 判定到左右管线
    arrow("M 442 174 L 166 174 L 166 262", "PL/0（默认）", 260, 168)
    arrow("M 678 174 L 957 174 L 957 226 L 709 226 L 709 262", "C-（.cm / --lang=cminus）", 740, 168)
    arrow("M 278 288 L 298 288")
    arrow("M 413 312 L 413 328 L 166 328 L 166 342", "basic", 174, 338)
    arrow("M 413 312 L 413 342", "advanced", 422, 332)
    arrow("M 822 288 L 842 288")
    arrow("M 957 312 L 957 328 L 833 328 L 833 342")

    # 4. 汇合到共享 Module + 错误门禁
    box(330, 452, 460, 48, "共享中间表示 Module + ProvRegistry 溯源表 + DiagSink 诊断集", "PL/0 与 C- 在此完全合龙，进入统一门禁、优化与后端", "box-dark")
    arrow("M 288 424 L 288 476 L 328 476")
    arrow("M 832 424 L 832 476 L 792 476")

    diamond(560, 554, 118, 32, "存在 Error / Fatal？", "合规要求：有错不执行")
    arrow("M 560 500 L 560 520")

    # 有错路径
    box(760, 530, 310, 48, "停止代码生成与执行（executable = false）", "输出结构化中文诊断、源码区间与修复建议（pl0 fix）", "box")
    arrow("M 678 554 L 758 554", "是（报错退出）", 684, 546)

    # 无错路径 -> 优化开关 -> 多目标后端
    box(160, 530, 224, 48, "四元式优化器（-O0 / -O1 / -O2）", "PL/0 执行 5 趟优化；C-/扩展保守跳过记 Remark", "box-tint")
    arrow("M 442 554 L 386 554", "否（无错放行）", 392, 546)

    # 多目标执行与工具输出
    box(34, 628, 240, 60, "P-code 生成与假想机（默认）", "compile_module(..., ProvRegistry*)\nVM 执行 / trace / 可逆调试")
    box(296, 628, 224, 60, "WebAssembly 目标（--target=wasm）", "λ 提升支持嵌套过程\n输出 .wasm 并由浏览器/Node 验证")
    box(542, 628, 224, 60, "LLVM IR 目标（--target=llvm）", "生成可由 Clang 编译的 .ll 目标\n支持多目标差分验证")
    box(788, 628, 298, 60, "讲解、自测、格式化与 LSP 交互", "explain --at（含 PCode/Run 溯源）\nquiz / check / fmt / lsp")

    arrow("M 272 578 L 272 602 L 154 602 L 154 626")
    arrow("M 272 578 L 272 602 L 408 602 L 408 626")
    arrow("M 272 578 L 272 602 L 654 602 L 654 626")
    arrow("M 272 578 L 272 602 L 937 602 L 937 626", "视图与溯源查询", 760, 597, dashed=True)

    # 底部注释栏
    svg.append('  <line class="divider" x1="28" y1="706" x2="1092" y2="706"/>')
    svg.append(
        '  <text class="small" x="28" y="726">'
        "注：pl0 fmt 与 pl0 lsp 直接复用 PL/0 词法与递归下降前端（LSP 同时缓存 advanced 档 CompileResult 与 ExplainIndex）；"
        "参考解释器 oracle/pl0ref 独立执行源程序用于三方差分验证。</text>"
    )
    svg.append("</svg>")
    return "\n".join(svg) + "\n"


# ============================================================================
# 6. 主入口与索引生成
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

    # 2a. 具体分析树
    pt_nodes = {n["id"]: n for n in data["parse_tree"]}
    pt_root = next(n["id"] for n in data["parse_tree"] if n["parent"] is None)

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

    # 2b. 抽象语法树 AST
    ast_svg, ast_dot = render_ast_tree(data["ast"], data["symtab"])
    write_utf8_lf(out_dir / "fact_ast.svg", ast_svg)
    write_utf8_lf(out_dir / "fact_ast.dot", ast_dot)

    # 2c. 带注释分析树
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

    # 2d. 属性依赖图
    ag_svg, ag_dot = render_attribute_graph(data["attribute_graph"], data["parse_tree"])
    write_utf8_lf(out_dir / "fact_attribute_graph.svg", ag_svg)
    write_utf8_lf(out_dir / "fact_attribute_graph.dot", ag_dot)

    # 2e. 四元式基本块与控制流图 CFG
    cfg_svg, cfg_dot = render_cfg(data["quad"], data["symtab"])
    write_utf8_lf(out_dir / "fact_cfg.svg", cfg_svg)
    write_utf8_lf(out_dir / "fact_cfg.dot", cfg_dot)

    # 3. 总体架构图与端到端运行流程图
    write_utf8_lf(out_dir / "architecture.svg", render_architecture_svg())
    write_utf8_lf(out_dir / "runtime_flow.svg", render_runtime_flow_svg())

    # 4. 插图目录 README.md
    railroad_svgs = sorted(p.name for p in railroad_dir.glob("*.svg"))
    readme = [
        "# 报告自动生成插图目录（`docs/report/figures`）",
        "",
        "本目录全部矢量图均由程序自动生成（独创点⑫，零手工截图、零外部依赖、黑白打印可读、逐字节确定性），重新生成命令：",
        "",
        "```sh",
        "python3 tools/report/figures.py --pl0 <pl0 可执行文件路径> --out docs/report/figures",
        "```",
        "",
        "## 插图清单与对应章节",
        "",
        "| 文件 | 内容说明 | 对应章节 | 来源 |",
        "|---|---|---|---|",
        "| [architecture.svg](architecture.svg) | PL/0 Lens 系统总体架构图（多前端、事件/溯源总线、中端、优化、多目标后端与工具链） | 第 3 章 系统设计 | `tools/report/figures.py` |",
        "| [runtime_flow.svg](runtime_flow.svg) | 端到端编译与运行流程图（含 `PL/0` / `C-` 双管线、`basic` / `advanced` 分流及 `-O0/-O1/-O2`） | 第 3 章 系统设计 | `tools/report/figures.py` |",
        f"| [railroad/overview.svg](railroad/overview.svg) 及 [railroad/index.md](railroad/index.md) | 严格 PL/0 文法 EBNF 铁路图全集（{len(railroad_svgs)} 张 SVG：全部 35 个非终结符独立图 + 核心构型总览） | 第 2 章 语言定义、第 5 章 语法分析 | `pl0 grammar --railroad` |",
        "| [fact_parse_tree.svg](fact_parse_tree.svg)（[.dot](fact_parse_tree.dot)） | 阶乘贯穿例（`examples/fact.pl0`）具体分析树（252 节点） | 第 5 章 语法分析 | `pl0 dump --what=parse_tree` |",
        "| [fact_ast.svg](fact_ast.svg)（[.dot](fact_ast.dot)） | 阶乘贯穿例抽象语法树 AST（49 节点，含 SymId 绑定） | 第 5、6 章 语法与语义 | `pl0 dump --what=ast` |",
        "| [fact_annotated_tree.svg](fact_annotated_tree.svg)（[.dot](fact_annotated_tree.dot)） | 阶乘贯穿例带注释分析树（挂载 185 条属性实例） | 第 6 章 语义分析与属性文法 | `pl0 dump --what=annotated_tree` |",
        "| [fact_attribute_graph.svg](fact_attribute_graph.svg)（[.dot](fact_attribute_graph.dot)） | 阶乘贯穿例属性依赖与回填 DAG（185 属性、151 边） | 第 6、7 章 属性文法与回填 | `pl0 dump --what=attribute_graph` |",
        "| [fact_cfg.svg](fact_cfg.svg)（[.dot](fact_cfg.dot)） | 阶乘贯穿例主程序 `demo` 与递归过程 `fact` 四元式基本块与控制流图 | 第 7、8 章 中间代码与优化 | `pl0 dump --what=quad,symtab` |",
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
