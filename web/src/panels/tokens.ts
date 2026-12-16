/**
 * 程序名：panels/tokens.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：面板 1 — Token 流视图：展示种别码、词素、属性、位置，支持逐个播放并与源码联动。
 */

import { clearNode, el, linksFromRange } from "../model";
import type { WorkbenchModel } from "../types";
import { createEmptyTip, formatPos, scrollChildIntoView, type PanelHost } from "./common";

export class TokensPanel {
  readonly root: HTMLElement;
  private controls: HTMLElement;
  private slider: HTMLInputElement;
  private counter: HTMLElement;
  private playBtn: HTMLButtonElement;
  private tableWrap: HTMLElement;
  private tbody: HTMLTableSectionElement;
  private rows: HTMLTableRowElement[] = [];
  private model: WorkbenchModel | null = null;
  private idx = 0;
  private timer: ReturnType<typeof setInterval> | null = null;

  constructor(private host: PanelHost) {
    this.root = el("div", "stage-panel tokens-panel");
    this.controls = el("div", "subbar");

    const btnReset = el("button", "", "⏮");
    btnReset.title = "首个 Token";
    btnReset.onclick = () => {
      this.stop();
      this.select(0, true);
    };
    const btnPrev = el("button", "", "◀");
    btnPrev.title = "上一个 Token";
    btnPrev.onclick = () => {
      this.stop();
      this.select(this.idx - 1, true);
    };
    const btnNext = el("button", "", "▶");
    btnNext.title = "下一个 Token";
    btnNext.onclick = () => {
      this.stop();
      this.select(this.idx + 1, true);
    };
    this.playBtn = el("button", "", "播放");
    this.playBtn.onclick = () => this.togglePlay();

    this.slider = document.createElement("input");
    this.slider.type = "range";
    this.slider.className = "sub-slider";
    this.slider.min = "0";
    this.slider.max = "0";
    this.slider.value = "0";
    this.slider.oninput = () => {
      this.stop();
      this.select(Number(this.slider.value), true);
    };

    this.counter = el("span", "sub-meta", "0 / 0");
    this.controls.append(btnReset, btnPrev, btnNext, this.playBtn, this.slider, this.counter);

    this.tableWrap = el("div", "table-scroll");
    const table = el("table", "data-table");
    const thead = document.createElement("thead");
    const hr = document.createElement("tr");
    for (const h of ["#", "种别码", "种类名", "词素", "属性值", "位置"]) {
      hr.appendChild(el("th", "", h));
    }
    thead.appendChild(hr);
    this.tbody = document.createElement("tbody");
    table.append(thead, this.tbody);
    this.tableWrap.appendChild(table);

    this.root.append(this.controls, this.tableWrap);
  }

  render(model: WorkbenchModel | null): void {
    this.stop();
    this.model = model;
    this.rows = [];
    clearNode(this.tbody);

    if (!model || model.tokens.length === 0) {
      this.slider.max = "0";
      this.slider.value = "0";
      this.counter.textContent = "0 / 0";
      const tr = document.createElement("tr");
      const td = el("td", "empty-cell", model?.lang === "cminus" ? "C− 暂不提供 Token 流视图" : "暂无 Token 数据");
      td.colSpan = 6;
      tr.appendChild(td);
      this.tbody.appendChild(tr);
      return;
    }

    for (let i = 0; i < model.tokens.length; i++) {
      const t = model.tokens[i];
      const tr = document.createElement("tr");
      tr.className = "click-row";
      tr.append(
        el("td", "num", String(i)),
        el("td", "num", String(t.kind)),
        el("td", "mono tag-text", t.name),
        el("td", "mono", t.lexeme || "(EOF)"),
        el("td", "num", String(t.value)),
        el("td", "mono", formatPos(t.range))
      );
      tr.onclick = () => {
        this.stop();
        this.select(i, true);
      };
      this.tbody.appendChild(tr);
      this.rows.push(tr);
    }

    this.slider.max = String(Math.max(0, model.tokens.length - 1));
    this.idx = 0;
    this.select(0, false);
  }

  private select(nextIdx: number, notify: boolean): void {
    if (!this.model || this.model.tokens.length === 0) return;
    const clamped = Math.max(0, Math.min(this.model.tokens.length - 1, nextIdx));
    if (this.rows[this.idx]) this.rows[this.idx].classList.remove("active");
    this.idx = clamped;
    this.slider.value = String(clamped);
    this.counter.textContent = `${clamped + 1} / ${this.model.tokens.length}`;
    const row = this.rows[clamped];
    if (row) {
      row.classList.add("active");
      scrollChildIntoView(this.tableWrap, row);
    }
    if (notify) {
      const tok = this.model.tokens[clamped];
      this.host.applyLinks(linksFromRange(this.model, tok.range), true);
      this.host.revealRange(tok.range);
    }
  }

  private togglePlay(): void {
    if (!this.model || this.model.tokens.length === 0) return;
    if (this.timer !== null) {
      this.stop();
      return;
    }
    if (this.idx >= this.model.tokens.length - 1) this.select(0, true);
    this.playBtn.textContent = "暂停";
    this.timer = setInterval(() => {
      if (!this.model || this.idx >= this.model.tokens.length - 1) {
        this.stop();
      } else {
        this.select(this.idx + 1, true);
      }
    }, 260);
  }

  stop(): void {
    if (this.timer !== null) {
      clearInterval(this.timer);
      this.timer = null;
    }
    this.playBtn.textContent = "播放";
  }
}

export { createEmptyTip };
