/**
 * 程序名：panels/backpatch.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：面板 6 — 回填账本视图：时间轴展示每次 makelist/merge/backpatch 前后值；
 *       advanced 档位另支持查看 backpatch_bottom_up、reductions 与 bottom_up_equal 核对徽章。
 */

import { clearNode, el, linksFromProv, operandText, procDisplayName } from "../model";
import type { PatchEntry, WorkbenchModel } from "../types";
import { createEmptyTip, formatPos, type PanelHost } from "./common";

type BackpatchTab = "top_down" | "bottom_up" | "reductions";

const OP_ZH: Record<string, string> = {
  makelist: "建链 makelist",
  merge: "并链 merge",
  backpatch: "回填 backpatch",
};

export class BackpatchPanel {
  readonly root: HTMLElement;
  private tab: BackpatchTab = "top_down";
  private btnTopDown: HTMLButtonElement;
  private btnBottomUp: HTMLButtonElement;
  private btnReductions: HTMLButtonElement;
  private equalBadge: HTMLElement;
  private body: HTMLElement;
  private model: WorkbenchModel | null = null;

  constructor(private host: PanelHost) {
    this.root = el("div", "stage-panel backpatch-panel");

    const bar = el("div", "subbar");
    this.btnTopDown = el("button", "seg on", "回填账本");
    this.btnBottomUp = el("button", "seg", "自底向上回填");
    this.btnReductions = el("button", "seg", "归约步表");
    this.equalBadge = el("span", "equal-badge");

    this.btnTopDown.onclick = () => this.setTab("top_down");
    this.btnBottomUp.onclick = () => this.setTab("bottom_up");
    this.btnReductions.onclick = () => this.setTab("reductions");

    bar.append(this.btnTopDown, this.btnBottomUp, this.btnReductions, this.equalBadge);
    this.body = el("div", "list-scroll");
    this.root.append(bar, this.body);
  }

  private setTab(next: BackpatchTab): void {
    this.tab = next;
    this.updateButtons();
    this.draw();
  }

  private updateButtons(): void {
    const adv = Boolean(this.model && this.model.lang === "pl0" && this.model.profile === "advanced");
    this.btnBottomUp.disabled = !adv;
    this.btnReductions.disabled = !adv;
    this.btnBottomUp.title = adv ? "" : "仅 advanced 档位可用";
    this.btnReductions.title = adv ? "" : "仅 advanced 档位可用";
    if (!adv && this.tab !== "top_down") this.tab = "top_down";

    this.btnTopDown.className = this.tab === "top_down" ? "seg on" : "seg";
    this.btnBottomUp.className = this.tab === "bottom_up" ? "seg on" : "seg";
    this.btnReductions.className = this.tab === "reductions" ? "seg on" : "seg";

    if (adv && this.model && this.model.bottomUpEqual !== null) {
      this.equalBadge.className = this.model.bottomUpEqual ? "equal-badge ok" : "equal-badge bad";
      this.equalBadge.textContent = this.model.bottomUpEqual
        ? "✔ 自底向上四元式一致"
        : "✘ 自底向上四元式存在差异";
    } else {
      this.equalBadge.className = "equal-badge";
      this.equalBadge.textContent = "";
    }
  }

  render(model: WorkbenchModel | null): void {
    this.model = model;
    this.updateButtons();
    this.draw();
  }

  private draw(): void {
    clearNode(this.body);
    if (!this.model) {
      this.body.appendChild(createEmptyTip("编译成功后显示回填账本"));
      return;
    }
    if (this.model.lang === "cminus") {
      this.body.appendChild(createEmptyTip("C− 暂不提供回填账本视图"));
      return;
    }

    if (this.tab === "reductions") {
      this.drawReductions();
      return;
    }
    const entries = this.tab === "bottom_up" ? this.model.backpatchBottomUp : this.model.backpatch;
    this.drawLedger(entries);
  }

  private drawLedger(entries: PatchEntry[]): void {
    if (!this.model || entries.length === 0) {
      this.body.appendChild(createEmptyTip("当前程序没有控制流回填记录"));
      return;
    }

    const timeline = el("div", "bp-timeline");
    for (const item of entries) {
      const card = el("div", `bp-card bp-${item.op}`);
      const head = el("div", "bp-head");
      head.append(
        el("span", "bp-seq", `#${item.seq}`),
        el("span", `bp-op op-${item.op}`, OP_ZH[item.op] || item.op),
        el("span", "sub-meta", procDisplayName(this.model, item.proc))
      );

      const detail = el("div", "bp-detail mono");
      const parts: string[] = [];
      if (item.inputs.length > 0) {
        parts.push(`输入链：${item.inputs.map((arr) => `[${arr.join(", ")}]`).join(" + ")}`);
      }
      parts.push(`位置集合：[${item.sites.join(", ")}]`);
      if (item.target !== null && item.target !== undefined) {
        parts.push(`回填目标：(${item.target})`);
      }
      detail.textContent = parts.join(" · ");
      card.append(head, detail);

      if (item.changes.length > 0) {
        const changesBox = el("div", "bp-changes");
        for (const ch of item.changes) {
          const line = el(
            "div",
            "bp-change mono",
            `四元式 #${ch.index}：${operandText(this.model, ch.before)}  →  ${operandText(this.model, ch.after)}`
          );
          changesBox.appendChild(line);
        }
        card.appendChild(changesBox);
      }

      card.onclick = () => {
        if (!this.model) return;
        const links = linksFromProv(this.model, item.prov);
        this.host.applyLinks(links, true);
        if (links.range) this.host.revealRange(links.range);
      };
      timeline.appendChild(card);
    }
    this.body.appendChild(timeline);
  }

  private drawReductions(): void {
    if (!this.model || this.model.reductions.length === 0) {
      this.body.appendChild(createEmptyTip("暂无自底向上归约步记录"));
      return;
    }
    const table = el("table", "data-table");
    const thead = document.createElement("thead");
    const hr = document.createElement("tr");
    for (const h of ["#", "归约规则", "栈深变化", "触发动作", "位置"]) {
      hr.appendChild(el("th", "", h));
    }
    thead.appendChild(hr);
    const tbody = document.createElement("tbody");
    for (const r of this.model.reductions) {
      const tr = document.createElement("tr");
      tr.className = "click-row";
      tr.append(
        el("td", "num", String(r.seq)),
        el("td", "mono strong", r.rule),
        el("td", "mono", `${r.stack_before} → ${r.stack_after}`),
        el("td", "mono", r.actions.join(", ") || "-"),
        el("td", "mono", formatPos(r.range))
      );
      tr.onclick = () => {
        if (this.model) {
          this.host.revealRange(r.range);
        }
      };
      tbody.appendChild(tr);
    }
    table.append(thead, tbody);
    this.body.appendChild(table);
  }
}
