/**
 * 程序名：panels/cfg_view.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：面板 8 — CFG 控制流图视图：由 src/cfg.ts 从四元式计算基本块与边，
 *       支持优化前/优化后切换、缩放与点击联动源码/四元式。
 */

import { buildModuleCfg, type CfgBlock, type FunctionCfg } from "../cfg";
import { clearNode, el, linksFromQuad } from "../model";
import type { WorkbenchModel } from "../types";
import { createEmptyTip, type PanelHost } from "./common";

const SVG_NS = "http://www.w3.org/2000/svg";

function svgEl(tag: string, attrs: Record<string, string>): SVGElement {
  const node = document.createElementNS(SVG_NS, tag);
  for (const [k, v] of Object.entries(attrs)) node.setAttribute(k, v);
  return node;
}

export class CfgPanel {
  readonly root: HTMLElement;
  private which: "orig" | "opt" = "orig";
  private zoom = 100;
  private btnOrig: HTMLButtonElement;
  private btnOpt: HTMLButtonElement;
  private zoomLabel: HTMLElement;
  private canvas: HTMLElement;
  private model: WorkbenchModel | null = null;

  constructor(private host: PanelHost) {
    this.root = el("div", "stage-panel cfg-panel");

    const bar = el("div", "subbar");
    this.btnOrig = el("button", "seg on", "优化前 CFG");
    this.btnOpt = el("button", "seg", "优化后 CFG");
    this.btnOrig.onclick = () => this.setWhich("orig");
    this.btnOpt.onclick = () => this.setWhich("opt");

    const btnOut = el("button", "", "−");
    btnOut.onclick = () => this.setZoom(this.zoom - 15);
    this.zoomLabel = el("span", "sub-meta", "100%");
    const btnIn = el("button", "", "+");
    btnIn.onclick = () => this.setZoom(this.zoom + 15);

    bar.append(this.btnOrig, this.btnOpt, btnOut, this.zoomLabel, btnIn);
    this.canvas = el("div", "graph-scroll");
    this.root.append(bar, this.canvas);
  }

  private setWhich(next: "orig" | "opt"): void {
    this.which = next;
    this.updateButtons();
    this.draw();
  }

  private setZoom(next: number): void {
    this.zoom = Math.max(55, Math.min(190, next));
    this.zoomLabel.textContent = `${this.zoom}%`;
    this.draw();
  }

  private updateButtons(): void {
    const canOpt = Boolean(this.model && this.model.level > 0);
    this.btnOpt.disabled = !canOpt;
    this.btnOpt.title = canOpt ? "" : "-O0 未优化";
    if (!canOpt && this.which === "opt") this.which = "orig";
    this.btnOrig.className = this.which === "orig" ? "seg on" : "seg";
    this.btnOpt.className = this.which === "opt" ? "seg on" : "seg";
  }

  render(model: WorkbenchModel | null): void {
    this.model = model;
    this.updateButtons();
    this.draw();
  }

  private draw(): void {
    clearNode(this.canvas);
    if (!this.model) {
      this.canvas.appendChild(createEmptyTip("编译成功后显示控制流图"));
      return;
    }

    const funcs = this.which === "opt" ? this.model.optFuncs : this.model.origFuncs;
    const cfgs = buildModuleCfg(funcs, this.model.symbols);
    if (cfgs.length === 0) {
      this.canvas.appendChild(createEmptyTip("暂无控制流图数据"));
      return;
    }

    // 计算每个函数在平铺数组里的起始偏移，点击块时联动四元式
    const flatList = this.which === "opt" ? this.model.opt : this.model.orig;
    const funcStartByProc = new Map<number, number>();
    for (const f of flatList.funcs) funcStartByProc.set(f.proc, f.start);

    for (const cfg of cfgs) {
      const card = el("div", "cfg-func-card");
      card.appendChild(
        el(
          "div",
          "pane-subtitle",
          `${cfg.name}（层 ${cfg.level} · ${cfg.blocks.length} 个基本块 · ${cfg.edges.length} 条边）`
        )
      );
      card.appendChild(this.renderFuncSvg(cfg, funcStartByProc.get(cfg.proc) ?? 0));
      this.canvas.appendChild(card);
    }
  }

  private renderFuncSvg(cfg: FunctionCfg, flatStart: number): SVGElement {
    const byLayer = new Map<number, CfgBlock[]>();
    let maxLayer = 0;
    for (const b of cfg.blocks) {
      maxLayer = Math.max(maxLayer, b.layer);
      const list = byLayer.get(b.layer) || [];
      list.push(b);
      byLayer.set(b.layer, list);
    }

    const lineH = 16;
    const headH = 22;
    const sideCorridor = 64; // 左右预留跨层绕行与回边走廊，彻底避免边穿过中间基本块
    const padX = 24 + sideCorridor;
    const padY = 20;
    const gapX = 36;
    const gapY = 44;

    const sizes = new Map<number, { w: number; h: number }>();
    for (const b of cfg.blocks) {
      let maxChars = `B${b.id} [${b.start}..${b.end}]`.length;
      for (const line of b.lines) maxChars = Math.max(maxChars, line.length);
      const w = Math.max(150, Math.min(340, maxChars * 7.4 + 22));
      const h = headH + b.lines.length * lineH + 10;
      sizes.set(b.id, { w, h });
    }

    // 计算每层宽高并居中对齐
    const rowWidths: number[] = [];
    const rowHeights: number[] = [];
    let maxRowW = 200;
    for (let l = 0; l <= maxLayer; l++) {
      const row = byLayer.get(l) || [];
      let rw = 0;
      let rh = 0;
      for (let i = 0; i < row.length; i++) {
        const s = sizes.get(row[i].id)!;
        rw += s.w + (i > 0 ? gapX : 0);
        rh = Math.max(rh, s.h);
      }
      rowWidths.push(rw);
      rowHeights.push(rh);
      maxRowW = Math.max(maxRowW, rw);
    }
    const totalW = maxRowW + padX * 2;

    const pos = new Map<number, { x: number; y: number; w: number; h: number }>();
    let curY = padY;
    let minBlockX = totalW;
    let maxBlockRight = 0;
    for (let l = 0; l <= maxLayer; l++) {
      const row = byLayer.get(l) || [];
      let curX = (totalW - rowWidths[l]) / 2;
      for (const b of row) {
        const s = sizes.get(b.id)!;
        pos.set(b.id, { x: curX, y: curY, w: s.w, h: s.h });
        minBlockX = Math.min(minBlockX, curX);
        maxBlockRight = Math.max(maxBlockRight, curX + s.w);
        curX += s.w + gapX;
      }
      curY += rowHeights[l] + gapY;
    }
    const totalH = Math.max(120, curY - gapY + padY);
    const scale = this.zoom / 100;

    const svg = svgEl("svg", {
      class: "cfg-svg",
      width: String(Math.round(totalW * scale)),
      height: String(Math.round(totalH * scale)),
      viewBox: `0 0 ${totalW} ${totalH}`,
    });

    const defs = svgEl("defs", {});
    for (const [id, fill] of [
      ["cfg-arr", "#4b5563"],
      ["cfg-arr-t", "#1a7f37"],
      ["cfg-arr-f", "#cf222e"],
      ["cfg-arr-back", "#8250df"],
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

    // 画边（回边走最外侧右走廊；跨层边按起点偏左/偏右沿对应外侧走廊绕行，不穿过中间基本块）
    let backIdx = 0;
    let leftLaneIdx = 0;
    let rightLaneIdx = 0;
    const centerX = totalW / 2;

    for (const e of cfg.edges) {
      const a = pos.get(e.from);
      const b = pos.get(e.to);
      if (!a || !b) continue;

      let d = "";
      let lx = 0;
      let ly = 0;
      if (e.isBackEdge) {
        const laneX = Math.min(totalW - 14, maxBlockRight + 42 + (backIdx++ % 3) * 14);
        const y1 = a.y + a.h / 2;
        const y2 = b.y + b.h / 2;
        d = `M ${a.x + a.w} ${y1} L ${laneX} ${y1} L ${laneX} ${y2} L ${b.x + b.w} ${y2}`;
        lx = laneX - 6;
        ly = (y1 + y2) / 2 - 4;
      } else if (e.isCrossLayer) {
        // 跨层跳转边（如 B2 -> B4）：绕开中间层基本块，从左侧或右侧外走廊折线绕行
        const goLeft = a.x + a.w / 2 < centerX;
        const y1 = a.y + a.h * 0.65;
        const y2 = b.y + b.h * 0.5;
        if (goLeft) {
          const laneX = Math.max(14, minBlockX - 20 - (leftLaneIdx++ % 4) * 14);
          d = `M ${a.x} ${y1} L ${laneX} ${y1} L ${laneX} ${y2} L ${b.x} ${y2}`;
          lx = laneX + 12;
          ly = (y1 + y2) / 2;
        } else {
          const laneX = Math.min(totalW - 22, maxBlockRight + 20 + (rightLaneIdx++ % 4) * 14);
          d = `M ${a.x + a.w} ${y1} L ${laneX} ${y1} L ${laneX} ${y2} L ${b.x + b.w} ${y2}`;
          lx = laneX - 12;
          ly = (y1 + y2) / 2;
        }
      } else {
        const x1 = a.x + a.w / 2;
        const y1 = a.y + a.h;
        const x2 = b.x + b.w / 2;
        const y2 = b.y;
        const midY = (y1 + y2) / 2;
        d = `M ${x1} ${y1} C ${x1} ${midY}, ${x2} ${midY}, ${x2} ${y2}`;
        lx = (x1 + x2) / 2 + (e.label === "T" ? -10 : e.label === "F" ? 10 : 0);
        ly = midY - 4;
      }

      const baseCls = e.isBackEdge
        ? "cfg-edge back"
        : e.label === "T"
          ? "cfg-edge edge-t"
          : e.label === "F"
            ? "cfg-edge edge-f"
            : "cfg-edge";
      const cls = e.isCrossLayer ? `${baseCls} cross-layer` : baseCls;
      const marker = e.isBackEdge
        ? "url(#cfg-arr-back)"
        : e.label === "T"
          ? "url(#cfg-arr-t)"
          : e.label === "F"
            ? "url(#cfg-arr-f)"
            : "url(#cfg-arr)";
      svg.appendChild(svgEl("path", { d, class: cls, "marker-end": marker }));

      if (e.label) {
        const text = svgEl("text", {
          x: String(lx),
          y: String(ly),
          class: `cfg-edge-label ${e.isBackEdge ? "back" : e.label === "T" ? "edge-t" : e.label === "F" ? "edge-f" : ""}`,
          "text-anchor": "middle",
        });
        text.textContent = e.label;
        svg.appendChild(text);
      }
    }

    // 画基本块
    for (const blk of cfg.blocks) {
      const r = pos.get(blk.id)!;
      const g = svgEl("g", { class: "cfg-block-g" });
      g.appendChild(
        svgEl("rect", {
          x: String(r.x),
          y: String(r.y),
          width: String(r.w),
          height: String(r.h),
          rx: "6",
          class: "cfg-block-rect",
        })
      );
      g.appendChild(
        svgEl("rect", {
          x: String(r.x),
          y: String(r.y),
          width: String(r.w),
          height: String(headH),
          rx: "6",
          class: "cfg-block-head",
        })
      );
      const title = svgEl("text", {
        x: String(r.x + 8),
        y: String(r.y + 15),
        class: "cfg-block-title",
      });
      title.textContent = `B${blk.id} [${blk.start}..${blk.end}]`;
      g.appendChild(title);

      for (let i = 0; i < blk.lines.length; i++) {
        const lt = svgEl("text", {
          x: String(r.x + 8),
          y: String(r.y + headH + 14 + i * lineH),
          class: "cfg-block-line",
        });
        lt.textContent = blk.lines[i];
        g.appendChild(lt);
      }

      g.addEventListener("click", () => {
        if (!this.model) return;
        const gIdx = flatStart + blk.start;
        this.host.applyLinks(linksFromQuad(this.model, this.which, gIdx), true);
      });
      svg.appendChild(g);
    }

    return svg;
  }
}
