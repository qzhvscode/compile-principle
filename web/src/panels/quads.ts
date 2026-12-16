/**
 * 程序名：panels/quads.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：面板 7 — 四元式前后对比与优化备注（quad、opt_quad、--remarks），沿用溯源对应与三栏联动。
 */

import {
  clearNode,
  el,
  linksFromQuad,
  linksFromRemark,
  procDisplayName,
  quadText,
} from "../model";
import type { LinkSelection, VmSnapshot, WorkbenchModel } from "../types";
import { createEmptyTip, scrollChildIntoView, type PanelHost } from "./common";

export class QuadsPanel {
  readonly root: HTMLElement;
  private statsBar: HTMLElement;
  private origBox: HTMLElement;
  private optBox: HTMLElement;
  private optCol: HTMLElement;
  private remarksBox: HTMLElement;
  private remarksWrap: HTMLElement;
  private origRows: HTMLElement[] = [];
  private optRows: HTMLElement[] = [];
  private execRows: HTMLElement[] = [];
  private model: WorkbenchModel | null = null;

  constructor(private host: PanelHost) {
    this.root = el("div", "stage-panel quads-panel");

    this.statsBar = el("div", "subbar quad-stats");

    const cols = el("div", "quad-columns");

    const origCol = el("div", "quad-col");
    origCol.appendChild(el("div", "pane-subtitle", "优化前四元式 (quad)"));
    this.origBox = el("div", "code-list");
    origCol.appendChild(this.origBox);

    this.optCol = el("div", "quad-col");
    this.optCol.appendChild(el("div", "pane-subtitle", "优化后四元式 (opt_quad)"));
    this.optBox = el("div", "code-list");
    this.optCol.appendChild(this.optBox);

    cols.append(origCol, this.optCol);

    this.remarksWrap = el("div", "remarks-section");
    this.remarksWrap.appendChild(el("div", "pane-subtitle", "优化备注 (--remarks)"));
    this.remarksBox = el("div", "code-list remarks-list");
    this.remarksWrap.appendChild(this.remarksBox);

    this.root.append(this.statsBar, cols, this.remarksWrap);
  }

  render(model: WorkbenchModel | null): void {
    this.model = model;
    this.origRows = [];
    this.optRows = [];
    this.execRows = [];
    clearNode(this.statsBar);
    clearNode(this.origBox);
    clearNode(this.optBox);
    clearNode(this.remarksBox);

    if (!model) {
      this.origBox.appendChild(createEmptyTip("编译成功后显示四元式"));
      return;
    }

    // 统计条
    const beforeCount = model.stats?.before ?? model.orig.quads.length;
    const afterCount = model.stats?.after ?? model.opt.quads.length;
    const saved = beforeCount > 0 ? Math.max(0, beforeCount - afterCount) : 0;
    const pct = beforeCount > 0 ? ((saved / beforeCount) * 100).toFixed(1) : "0.0";
    this.statsBar.append(
      el("span", "stat-chip", `优化级别：-O${model.level}`),
      el("span", "stat-chip", `优化前：${beforeCount} 条`),
      el("span", "stat-chip", `优化后：${afterCount} 条`),
      el(
        "span",
        saved > 0 ? "stat-chip good" : "stat-chip",
        model.level > 0 ? `精简：${saved} 条 (${pct}%)` : "-O0 未启用优化"
      )
    );

    this.renderQuadList(model, "orig", this.origBox, this.origRows);
    if (model.level > 0) {
      this.optCol.classList.remove("muted");
      this.renderQuadList(model, "opt", this.optBox, this.optRows);
    } else {
      this.optCol.classList.add("muted");
      this.optBox.appendChild(createEmptyTip("-O0 未优化，请切换 -O1 或 -O2 查看前后对比"));
    }

    if (model.level > 0 && model.remarks.length > 0) {
      this.remarksWrap.style.display = "";
      for (const r of model.remarks) {
        const row = el("div", "code-row remark-row");
        const tag = el("span", r.kind === "missed" ? "rm-tag missed" : "rm-tag", r.pass);
        row.append(tag, el("span", "", r.message));
        row.onclick = () => {
          this.host.applyLinks(linksFromRemark(model, r), true);
        };
        this.remarksBox.appendChild(row);
      }
    } else {
      this.remarksWrap.style.display = model.level > 0 ? "" : "none";
      if (model.level > 0) {
        this.remarksBox.appendChild(createEmptyTip("本级别未产生优化备注"));
      }
    }
  }

  private renderQuadList(
    model: WorkbenchModel,
    which: "orig" | "opt",
    box: HTMLElement,
    store: HTMLElement[]
  ): void {
    const list = model[which];
    if (list.quads.length === 0) {
      box.appendChild(createEmptyTip("无四元式"));
      return;
    }
    for (const fn of list.funcs) {
      box.appendChild(el("div", "code-fhead", procDisplayName(model, fn.proc)));
      for (let j = fn.start; j < fn.start + fn.count; j++) {
        const q = list.quads[j];
        const row = el("div", "code-row");
        row.append(el("span", "idx", String(q.index)), el("span", "mono", quadText(model, q)));
        row.onclick = () => {
          this.host.applyLinks(linksFromQuad(model, which, q.g), true);
        };
        box.appendChild(row);
        store[q.g] = row;
      }
    }
  }

  applyLinks(links: LinkSelection, scroll: boolean): void {
    const applyOne = (
      rows: HTMLElement[],
      map: Record<number, boolean>,
      box: HTMLElement
    ): void => {
      let first: HTMLElement | null = null;
      for (let k = 0; k < rows.length; k++) {
        const r = rows[k];
        if (!r) continue;
        if (map[k]) {
          r.classList.add("linked");
          if (!first) first = r;
        } else {
          r.classList.remove("linked");
        }
      }
      if (scroll && first) scrollChildIntoView(box, first);
    };
    applyOne(this.origRows, links.orig, this.origBox);
    applyOne(this.optRows, links.opt, this.optBox);
  }

  applyExec(model: WorkbenchModel, snap: VmSnapshot): void {
    for (const r of this.execRows) r.classList.remove("exec", "exec-soft");
    this.execRows = [];
    if (snap.p < 0 || snap.p >= model.pcode.length) return;
    const ins = model.pcode[snap.p];
    const q = model.active.quads[ins.quad];
    if (!q) return;

    const targetRows = model.level > 0 ? this.optRows : this.origRows;
    const targetBox = model.level > 0 ? this.optBox : this.origBox;
    const row = targetRows[q.g];
    if (row) {
      row.classList.add("exec");
      this.execRows.push(row);
      scrollChildIntoView(targetBox, row);
    }
    if (model.level > 0 && q.prov > 0) {
      for (let j = 0; j < model.orig.quads.length; j++) {
        if (model.orig.quads[j].prov === q.prov && this.origRows[j]) {
          this.origRows[j].classList.add("exec-soft");
          this.execRows.push(this.origRows[j]);
        }
      }
    }
  }
}
