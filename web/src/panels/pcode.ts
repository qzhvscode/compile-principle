/**
 * 程序名：panels/pcode.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：面板 9 — P-code 目标代码视图：按过程分组、悬停显示中文指令说明、三栏联动与当前 PC 高亮。
 */

import {
  clearNode,
  el,
  instrHelp,
  linksFromPcode,
  OPR_NAMES,
  procDisplayName,
} from "../model";
import type { LinkSelection, VmSnapshot, WorkbenchModel } from "../types";
import { createEmptyTip, scrollChildIntoView, type PanelHost } from "./common";

export class PcodePanel {
  readonly root: HTMLElement;
  private listBox: HTMLElement;
  private rows: HTMLElement[] = [];
  private execRow: HTMLElement | null = null;

  constructor(private host: PanelHost) {
    this.root = el("div", "stage-panel pcode-panel");
    this.listBox = el("div", "code-list");
    this.root.appendChild(this.listBox);
  }

  render(model: WorkbenchModel | null): void {
    this.rows = [];
    this.execRow = null;
    clearNode(this.listBox);
    if (!model || model.pcode.length === 0) {
      this.listBox.appendChild(createEmptyTip("编译成功后显示 P-code 指令"));
      return;
    }

    for (let k = 0; k < model.pcode.length; k++) {
      const ins = model.pcode[k];
      if (model.entryProc[k] !== undefined) {
        this.listBox.appendChild(el("div", "code-fhead", procDisplayName(model, model.entryProc[k])));
      }
      const row = el("div", "code-row");
      row.title = instrHelp(ins);
      row.append(
        el("span", "idx", String(k)),
        el("span", "op-code", ins.op),
        el("span", "mono", ` ${ins.l}, ${ins.a}`)
      );
      if (ins.op === "OPR" && ins.a !== 0 && OPR_NAMES[ins.a]) {
        row.appendChild(el("span", "op-note", OPR_NAMES[ins.a]));
      }
      row.onclick = () => {
        this.host.applyLinks(linksFromPcode(model, k), true);
      };
      this.listBox.appendChild(row);
      this.rows[k] = row;
    }
  }

  applyLinks(links: LinkSelection, scroll: boolean): void {
    let first: HTMLElement | null = null;
    for (let k = 0; k < this.rows.length; k++) {
      const row = this.rows[k];
      if (!row) continue;
      if (links.pcode[k]) {
        row.classList.add("linked");
        if (!first) first = row;
      } else {
        row.classList.remove("linked");
      }
    }
    if (scroll && first) scrollChildIntoView(this.listBox, first);
  }

  applyExec(_model: WorkbenchModel, snap: VmSnapshot): void {
    if (this.execRow) {
      this.execRow.classList.remove("exec");
      this.execRow = null;
    }
    if (snap.p >= 0 && snap.p < this.rows.length) {
      const row = this.rows[snap.p];
      if (row) {
        row.classList.add("exec");
        this.execRow = row;
        scrollChildIntoView(this.listBox, row);
      }
    }
  }
}
