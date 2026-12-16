/**
 * 程序名：panels/events.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：面板 2 — 「规范事件与规则栈」视图：由 Enter/Exit 事件还原规则栈，支持前进/后退/播放与源码联动。
 *       （严格命名「规范事件与规则栈」，不冒充四引擎内部栈动画。）
 */

import { buildRuleStackTrace, type EventStep } from "../events_model";
import { clearNode, el, linksFromRange } from "../model";
import type { WorkbenchModel } from "../types";
import { createEmptyTip, formatPos, scrollChildIntoView, type PanelHost } from "./common";

export class EventsPanel {
  readonly root: HTMLElement;
  private slider: HTMLInputElement;
  private counter: HTMLElement;
  private playBtn: HTMLButtonElement;
  private split: HTMLElement;
  private listWrap: HTMLElement;
  private stackWrap: HTMLElement;
  private stepInfo: HTMLElement;
  private stackBox: HTMLElement;
  private rows: HTMLElement[] = [];
  private steps: EventStep[] = [];
  private model: WorkbenchModel | null = null;
  private idx = 0;
  private timer: ReturnType<typeof setInterval> | null = null;

  constructor(private host: PanelHost) {
    this.root = el("div", "stage-panel events-panel");

    const bar = el("div", "subbar");
    const b0 = el("button", "", "⏮");
    b0.title = "第 1 条事件";
    b0.onclick = () => {
      this.stop();
      this.show(0, true);
    };
    const bPrev = el("button", "", "◀ 后退");
    bPrev.onclick = () => {
      this.stop();
      this.show(this.idx - 1, true);
    };
    const bNext = el("button", "", "前进 ▶");
    bNext.onclick = () => {
      this.stop();
      this.show(this.idx + 1, true);
    };
    const bEnd = el("button", "", "⏭");
    bEnd.title = "最后一条事件";
    bEnd.onclick = () => {
      this.stop();
      this.show(this.steps.length - 1, true);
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
      this.show(Number(this.slider.value), true);
    };
    this.counter = el("span", "sub-meta", "0 / 0");
    bar.append(b0, bPrev, bNext, bEnd, this.playBtn, this.slider, this.counter);

    this.split = el("div", "split-two");
    this.listWrap = el("div", "list-scroll");
    this.stackWrap = el("div", "rule-stack-pane");
    this.stepInfo = el("div", "rule-step-info");
    this.stackBox = el("div", "rule-stack-box");
    this.stackWrap.append(el("div", "pane-subtitle", "当前规则栈（由 Enter/Exit 还原，栈顶在上）"), this.stepInfo, this.stackBox);
    this.split.append(this.listWrap, this.stackWrap);

    this.root.append(bar, this.split);
  }

  render(model: WorkbenchModel | null): void {
    this.stop();
    this.model = model;
    this.rows = [];
    this.steps = [];
    clearNode(this.listWrap);
    clearNode(this.stackBox);
    this.stepInfo.textContent = "";

    if (!model || model.events.length === 0) {
      this.slider.max = "0";
      this.slider.value = "0";
      this.counter.textContent = "0 / 0";
      this.listWrap.appendChild(
        createEmptyTip(model?.lang === "cminus" ? "C− 暂不提供规范事件与规则栈视图" : "暂无规范事件流")
      );
      return;
    }

    const trace = buildRuleStackTrace(model.events, model.tokens);
    this.steps = trace.steps;

    const frag = document.createDocumentFragment();
    for (let i = 0; i < this.steps.length; i++) {
      const st = this.steps[i];
      const row = el("div", `event-row ev-${st.event.kind.toLowerCase()}`);
      row.append(
        el("span", "idx", String(st.seq)),
        el("span", "ev-badge", st.event.kind),
        el("span", "mono", st.label),
        el("span", "ev-pos", formatPos(st.event.range))
      );
      row.onclick = () => {
        this.stop();
        this.show(i, true);
      };
      frag.appendChild(row);
      this.rows.push(row);
    }
    this.listWrap.appendChild(frag);

    this.slider.max = String(Math.max(0, this.steps.length - 1));
    this.idx = 0;
    this.show(0, false);
  }

  private show(nextIdx: number, notify: boolean): void {
    if (!this.model || this.steps.length === 0) return;
    const clamped = Math.max(0, Math.min(this.steps.length - 1, nextIdx));
    if (this.rows[this.idx]) this.rows[this.idx].classList.remove("active");
    this.idx = clamped;
    this.slider.value = String(clamped);
    this.counter.textContent = `${clamped + 1} / ${this.steps.length}`;

    const st = this.steps[clamped];
    const row = this.rows[clamped];
    if (row) {
      row.classList.add("active");
      scrollChildIntoView(this.listWrap, row);
    }

    this.stepInfo.textContent = `#${st.seq} ${st.detail} · 栈深 ${st.depthBefore} → ${st.depthAfter}`;
    clearNode(this.stackBox);
    if (st.stackAfter.length === 0) {
      this.stackBox.appendChild(el("div", "empty-tip", "（规则栈为空）"));
    } else {
      for (let k = st.stackAfter.length - 1; k >= 0; k--) {
        const fr = st.stackAfter[k];
        const card = el("div", k === st.stackAfter.length - 1 ? "rule-frame top" : "rule-frame");
        card.append(
          el("span", "mono", fr.name),
          el("span", "sub-meta", `Enter #${fr.enterSeq}`)
        );
        this.stackBox.appendChild(card);
      }
    }

    if (notify) {
      this.host.applyLinks(linksFromRange(this.model, st.event.range), true);
      this.host.revealRange(st.event.range);
    }
  }

  private togglePlay(): void {
    if (this.steps.length === 0) return;
    if (this.timer !== null) {
      this.stop();
      return;
    }
    if (this.idx >= this.steps.length - 1) this.show(0, true);
    this.playBtn.textContent = "暂停";
    this.timer = setInterval(() => {
      if (this.idx >= this.steps.length - 1) this.stop();
      else this.show(this.idx + 1, true);
    }, 160);
  }

  stop(): void {
    if (this.timer !== null) {
      clearInterval(this.timer);
      this.timer = null;
    }
    this.playBtn.textContent = "播放";
  }
}
