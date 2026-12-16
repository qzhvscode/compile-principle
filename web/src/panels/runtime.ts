/**
 * 程序名：panels/runtime.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：面板 10 — 运行栈与活动记录视图：直接复用 web/js/stack.js 的 renderStack 与 renderFrames
 *       （静态链实线、动态链虚线、修复后的深栈 B/T 保底显示），随单步/后退/播放实时刷新。
 */

import { renderFrames, renderStack } from "../../js/stack.js";
import { clearNode, el } from "../model";
import type { VmSnapshot, WorkbenchModel } from "../types";
import { createEmptyTip } from "./common";

type RuntimeSub = "both" | "stack" | "frames";

export class RuntimePanel {
  readonly root: HTMLElement;
  private mode: RuntimeSub = "both";
  private btnBoth: HTMLButtonElement;
  private btnStack: HTMLButtonElement;
  private btnFrames: HTMLButtonElement;
  private split: HTMLElement;
  private stackPane: HTMLElement;
  private stackScroll: HTMLElement;
  private table: HTMLTableElement;
  private svg: SVGSVGElement;
  private framesPane: HTMLElement;
  private framesBox: HTMLElement;
  private lastModel: WorkbenchModel | null = null;
  private lastSnap: VmSnapshot | null = null;

  constructor() {
    this.root = el("div", "stage-panel runtime-panel");

    const bar = el("div", "subbar");
    this.btnBoth = el("button", "seg on", "并排视图");
    this.btnStack = el("button", "seg", "仅运行栈");
    this.btnFrames = el("button", "seg", "仅活动记录链");
    this.btnBoth.onclick = () => this.setMode("both");
    this.btnStack.onclick = () => this.setMode("stack");
    this.btnFrames.onclick = () => this.setMode("frames");

    const legend = el("span", "sub-meta", "实线=静态链 SL · 虚线=动态链 DL");
    bar.append(this.btnBoth, this.btnStack, this.btnFrames, legend);

    this.split = el("div", "runtime-split");

    this.stackPane = el("div", "runtime-pane");
    this.stackScroll = el("div", "stack-scroll");
    const stackInner = el("div", "stack-inner");
    this.table = document.createElement("table");
    this.table.className = "stack";
    this.svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    this.svg.setAttribute("class", "links");
    stackInner.append(this.table, this.svg);
    this.stackScroll.appendChild(stackInner);
    this.stackPane.appendChild(this.stackScroll);

    this.framesPane = el("div", "runtime-pane");
    this.framesBox = el("div", "frames");
    this.framesPane.appendChild(this.framesBox);

    this.split.append(this.stackPane, this.framesPane);
    this.root.append(bar, this.split);
  }

  private setMode(mode: RuntimeSub): void {
    this.mode = mode;
    this.btnBoth.className = mode === "both" ? "seg on" : "seg";
    this.btnStack.className = mode === "stack" ? "seg on" : "seg";
    this.btnFrames.className = mode === "frames" ? "seg on" : "seg";
    this.stackPane.style.display = mode === "frames" ? "none" : "";
    this.framesPane.style.display = mode === "stack" ? "none" : "";
    this.split.className = mode === "both" ? "runtime-split" : "runtime-split single";
    this.refresh();
  }

  clear(): void {
    this.lastModel = null;
    this.lastSnap = null;
    clearNode(this.table);
    clearNode(this.svg);
    clearNode(this.framesBox);
    this.framesBox.appendChild(createEmptyTip("运行程序后显示运行栈与活动记录链"));
  }

  showSnapshot(model: WorkbenchModel, snap: VmSnapshot): void {
    this.lastModel = model;
    this.lastSnap = snap;
    this.refresh();
  }

  refresh(): void {
    if (!this.lastModel || !this.lastSnap) return;
    if (!this.root.isConnected || this.root.offsetParent === null) return;
    const model = this.lastModel;
    const snap = this.lastSnap;

    if (this.mode !== "frames") {
      const rows = renderStack(model, snap, this.table, this.svg);
      const topRow = rows[snap.t] || rows[snap.b];
      if (topRow) {
        const y = this.table.offsetTop + topRow.offsetTop;
        if (
          y < this.stackScroll.scrollTop + 20 ||
          y > this.stackScroll.scrollTop + this.stackScroll.clientHeight - 30
        ) {
          this.stackScroll.scrollTop = Math.max(0, y - this.stackScroll.clientHeight / 3);
        }
      }
    }
    if (this.mode !== "stack") {
      renderFrames(model, snap, this.framesBox);
    }
  }
}
