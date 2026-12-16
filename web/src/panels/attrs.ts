/**
 * 程序名：panels/attrs.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：面板 4 — 带注释分析树 / 属性依赖图（仅 advanced 档位可用，虚线表示回填边）。
 */

import { clearNode, el, linksFromRange } from "../model";
import type { AttrInstance, ParseTreeNode, WorkbenchModel } from "../types";
import { createEmptyTip, formatPos, type PanelHost } from "./common";

const SVG_NS = "http://www.w3.org/2000/svg";
type AttrMode = "annotated" | "graph";

function svgEl(tag: string, attrs: Record<string, string>): SVGElement {
  const node = document.createElementNS(SVG_NS, tag);
  for (const [k, v] of Object.entries(attrs)) node.setAttribute(k, v);
  return node;
}

export class AttrsPanel {
  readonly root: HTMLElement;
  private mode: AttrMode = "graph";
  private zoom = 100;
  private btnAnnotated: HTMLButtonElement;
  private btnGraph: HTMLButtonElement;
  private zoomLabel: HTMLElement;
  private body: HTMLElement;
  private model: WorkbenchModel | null = null;
  private collapsed = new Set<number>();

  constructor(private host: PanelHost) {
    this.root = el("div", "stage-panel attrs-panel");

    const bar = el("div", "subbar");
    this.btnGraph = el("button", "seg on", "属性依赖图（虚线=回填边）");
    this.btnAnnotated = el("button", "seg", "带注释分析树");
    this.btnGraph.onclick = () => this.setMode("graph");
    this.btnAnnotated.onclick = () => this.setMode("annotated");

    const btnOut = el("button", "", "−");
    btnOut.onclick = () => this.setZoom(this.zoom - 15);
    this.zoomLabel = el("span", "sub-meta", "100%");
    const btnIn = el("button", "", "+");
    btnIn.onclick = () => this.setZoom(this.zoom + 15);

    bar.append(this.btnGraph, this.btnAnnotated, btnOut, this.zoomLabel, btnIn);
    this.body = el("div", "graph-scroll");
    this.root.append(bar, this.body);
  }

  private setMode(mode: AttrMode): void {
    this.mode = mode;
    this.btnGraph.className = mode === "graph" ? "seg on" : "seg";
    this.btnAnnotated.className = mode === "annotated" ? "seg on" : "seg";
    this.draw();
  }

  private setZoom(next: number): void {
    this.zoom = Math.max(50, Math.min(200, next));
    this.zoomLabel.textContent = `${this.zoom}%`;
    this.draw();
  }

  render(model: WorkbenchModel | null): void {
    this.model = model;
    this.collapsed.clear();
    this.draw();
  }

  private draw(): void {
    clearNode(this.body);
    if (!this.model) {
      this.body.appendChild(createEmptyTip("编译成功后显示属性视图"));
      return;
    }
    if (this.model.lang === "cminus") {
      this.body.appendChild(createEmptyTip("C− 暂不提供带注释分析树与属性依赖图"));
      return;
    }
    if (this.model.profile !== "advanced") {
      this.body.appendChild(createEmptyTip("当前为 basic 档位；请在顶部工具栏切换为 advanced 档位查看带注释分析树与属性依赖图。"));
      return;
    }

    if (this.mode === "annotated") {
      this.drawAnnotatedTree();
    } else {
      this.drawAttrGraph();
    }
  }

  private drawAnnotatedTree(): void {
    const data = this.model?.annotatedTree;
    if (!data || data.nodes.length === 0) {
      this.body.appendChild(createEmptyTip("暂无带注释分析树数据"));
      return;
    }
    const byId = new Map<number, ParseTreeNode>();
    for (const n of data.nodes) byId.set(n.id, n);
    const attrsByNode = new Map<number, AttrInstance[]>();
    for (const a of data.attributes) {
      const list = attrsByNode.get(a.node) || [];
      list.push(a);
      attrsByNode.set(a.node, list);
    }

    const wrap = el("div", "tree-zoom-inner");
    wrap.style.fontSize = `${(12.5 * this.zoom) / 100}px`;
    const root = data.nodes.find((n) => n.parent === null) ?? data.nodes[0];

    const renderNode = (node: ParseTreeNode): HTMLElement => {
      const item = el("div", "tree-node");
      const header = el("div", "tree-row");
      const kids = node.children
        .map((id) => byId.get(id))
        .filter((x): x is ParseTreeNode => Boolean(x));
      const isCol = this.collapsed.has(node.id);
      const toggle = el("button", "tree-toggle", kids.length ? (isCol ? "▸" : "▾") : "·");
      toggle.disabled = kids.length === 0;
      toggle.onclick = (e) => {
        e.stopPropagation();
        if (this.collapsed.has(node.id)) this.collapsed.delete(node.id);
        else this.collapsed.add(node.id);
        this.draw();
      };
      const labelText =
        node.kind === "Rule"
          ? node.rule || "?"
          : node.kind === "Token"
            ? node.lexeme || node.token_kind || ""
            : node.action || "";
      const body = el("span", "tree-label");
      body.append(
        el("span", "tree-badge badge-rule", `n${node.id}`),
        el("span", "mono", labelText),
        el("span", "tree-pos", formatPos(node.range))
      );
      header.onclick = () => {
        if (this.model) {
          this.host.applyLinks(linksFromRange(this.model, node.range), true);
          this.host.revealRange(node.range);
        }
      };
      header.append(toggle, body);
      item.appendChild(header);

      const nodeAttrs = attrsByNode.get(node.id);
      if (nodeAttrs && nodeAttrs.length > 0) {
        const attrBar = el("div", "attr-notes");
        for (const a of nodeAttrs) {
          attrBar.appendChild(el("span", "attr-pill mono", `${a.name} = ${a.value}`));
        }
        item.appendChild(attrBar);
      }

      if (kids.length > 0 && !isCol) {
        const box = el("div", "tree-children");
        for (const k of kids) box.appendChild(renderNode(k));
        item.appendChild(box);
      }
      return item;
    };

    wrap.appendChild(renderNode(root));
    this.body.appendChild(wrap);
  }

  private drawAttrGraph(): void {
    const graph = this.model?.attributeGraph;
    if (!graph || graph.attributes.length === 0) {
      this.body.appendChild(createEmptyTip("暂无属性依赖图数据"));
      return;
    }

    const attrs = graph.attributes;
    const edges = graph.edges;
    const nodeById = new Map<number, ParseTreeNode>();
    for (const n of this.model?.annotatedTree?.nodes || this.model?.parseTree || []) {
      nodeById.set(n.id, n);
    }

    // DAG 最长路径分层布局
    const layer = new Map<number, number>();
    for (const a of attrs) layer.set(a.id, 0);
    for (let r = 0; r < Math.min(attrs.length, 40); r++) {
      let changed = false;
      for (const e of edges) {
        const lu = layer.get(e.from) ?? 0;
        const lv = layer.get(e.to) ?? 0;
        if (lu + 1 > lv) {
          layer.set(e.to, lu + 1);
          changed = true;
        }
      }
      if (!changed) break;
    }

    const columns = new Map<number, AttrInstance[]>();
    let maxLayer = 0;
    for (const a of attrs) {
      const l = layer.get(a.id) ?? 0;
      maxLayer = Math.max(maxLayer, l);
      const list = columns.get(l) || [];
      list.push(a);
      columns.set(l, list);
    }

    const nodeW = 168;
    const nodeH = 40;
    const gapX = 56;
    const gapY = 18;
    const pad = 24;
    const pos = new Map<number, { x: number; y: number }>();
    let maxHeight = 140;

    for (let l = 0; l <= maxLayer; l++) {
      const col = columns.get(l) || [];
      const x = pad + l * (nodeW + gapX);
      for (let r = 0; r < col.length; r++) {
        const y = pad + r * (nodeH + gapY);
        pos.set(col[r].id, { x, y });
        maxHeight = Math.max(maxHeight, y + nodeH + pad);
      }
    }
    const width = pad * 2 + (maxLayer + 1) * nodeW + maxLayer * gapX;
    const scale = this.zoom / 100;

    const legend = el("div", "graph-legend");
    legend.append(
      el("span", "legend-item solid", "── 常规属性依赖"),
      el("span", "legend-item dashed", "- - 回填依赖边"),
      el("span", "sub-meta", `节点 ${attrs.length} · 边 ${edges.length}`)
    );
    this.body.appendChild(legend);

    const svg = svgEl("svg", {
      class: "attr-svg",
      width: String(Math.round(width * scale)),
      height: String(Math.round(maxHeight * scale)),
      viewBox: `0 0 ${width} ${maxHeight}`,
    });

    const defs = svgEl("defs", {});
    for (const [id, fill] of [
      ["attr-arrow", "#57606a"],
      ["attr-arrow-bp", "#cf222e"],
    ]) {
      const m = svgEl("marker", {
        id,
        viewBox: "0 0 8 8",
        refX: "7",
        refY: "4",
        markerWidth: "7",
        markerHeight: "7",
        orient: "auto",
      });
      m.appendChild(svgEl("path", { d: "M0,0 L8,4 L0,8 z", fill }));
      defs.appendChild(m);
    }
    svg.appendChild(defs);

    // 先画边
    for (const e of edges) {
      const p1 = pos.get(e.from);
      const p2 = pos.get(e.to);
      if (!p1 || !p2) continue;
      const x1 = p1.x + nodeW;
      const y1 = p1.y + nodeH / 2;
      const x2 = p2.x;
      const y2 = p2.y + nodeH / 2;
      const dx = Math.max(24, (x2 - x1) * 0.45);
      const d = `M ${x1} ${y1} C ${x1 + dx} ${y1}, ${x2 - dx} ${y2}, ${x2} ${y2}`;
      const path = svgEl("path", {
        d,
        class: e.is_backpatch ? "attr-edge backpatch" : "attr-edge",
        "marker-end": e.is_backpatch ? "url(#attr-arrow-bp)" : "url(#attr-arrow)",
      });
      const tip = svgEl("title", {});
      tip.textContent = e.is_backpatch && e.patch
        ? `${e.rule}（回填 #${e.patch.seq}，目标 (${e.patch.target})，位置 [${e.patch.sites.join(",")}]）`
        : e.rule;
      path.appendChild(tip);
      svg.appendChild(path);

      if (e.is_backpatch) {
        const lbl = svgEl("text", {
          x: String((x1 + x2) / 2),
          y: String((y1 + y2) / 2 - 4),
          class: "attr-edge-label backpatch",
          "text-anchor": "middle",
        });
        lbl.textContent = e.patch ? `回填→(${e.patch.target})` : e.rule;
        svg.appendChild(lbl);
      }
    }

    // 再画节点
    for (const a of attrs) {
      const p = pos.get(a.id);
      if (!p) continue;
      const g = svgEl("g", { class: "attr-node-g" });
      const rect = svgEl("rect", {
        x: String(p.x),
        y: String(p.y),
        width: String(nodeW),
        height: String(nodeH),
        rx: "5",
        class: "attr-node-rect",
      });
      const t1 = svgEl("text", { x: String(p.x + 8), y: String(p.y + 16), class: "attr-node-title" });
      t1.textContent = `a${a.id} · n${a.node}.${a.name}`;
      const t2 = svgEl("text", { x: String(p.x + 8), y: String(p.y + 32), class: "attr-node-val" });
      const valStr = a.value.length > 22 ? a.value.slice(0, 21) + "…" : a.value;
      t2.textContent = `= ${valStr}`;
      const tip = svgEl("title", {});
      tip.textContent = `a${a.id} n${a.node}.${a.name} = ${a.value}`;
      g.append(rect, t1, t2, tip);
      g.addEventListener("click", () => {
        const pn = nodeById.get(a.node);
        if (pn && this.model) {
          this.host.applyLinks(linksFromRange(this.model, pn.range), true);
          this.host.revealRange(pn.range);
        }
      });
      svg.appendChild(g);
    }

    this.body.appendChild(svg);
  }
}
