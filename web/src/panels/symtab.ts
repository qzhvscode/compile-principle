/**
 * 程序名：panels/symtab.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：面板 5 — 符号表与交叉引用（symtab、xref），支持声明与引用双向跳转。
 */

import { SYM_KIND_ZH } from "../language";
import { clearNode, el, linksFromRange } from "../model";
import type { SymbolInfo, WorkbenchModel, XrefEntry } from "../types";
import { createEmptyTip, formatPos, type PanelHost } from "./common";

const USE_ZH: Record<string, string> = { read: "读", write: "写", call: "调用" };

export class SymtabPanel {
  readonly root: HTMLElement;
  private tableWrap: HTMLElement;
  private tbody: HTMLTableSectionElement;
  private xrefBox: HTMLElement;
  private model: WorkbenchModel | null = null;
  private activeSymId: number | null = null;
  private symRows = new Map<number, HTMLTableRowElement>();

  constructor(private host: PanelHost) {
    this.root = el("div", "stage-panel symtab-panel");
    const split = el("div", "split-vert");

    this.tableWrap = el("div", "table-scroll");
    const table = el("table", "data-table");
    const thead = document.createElement("thead");
    const hr = document.createElement("tr");
    for (const h of ["ID", "名称", "种类", "层次", "偏移/值", "声明位置", "引用"]) {
      hr.appendChild(el("th", "", h));
    }
    thead.appendChild(hr);
    this.tbody = document.createElement("tbody");
    table.append(thead, this.tbody);
    this.tableWrap.appendChild(table);

    this.xrefBox = el("div", "xref-box");
    split.append(this.tableWrap, this.xrefBox);
    this.root.appendChild(split);
  }

  render(model: WorkbenchModel | null): void {
    this.model = model;
    this.activeSymId = null;
    this.symRows.clear();
    clearNode(this.tbody);
    clearNode(this.xrefBox);

    if (!model || model.symbolList.length === 0) {
      this.xrefBox.appendChild(createEmptyTip("编译成功后显示符号表与交叉引用"));
      return;
    }

    const xrefBySym = new Map<number, XrefEntry>();
    for (const x of model.xref) xrefBySym.set(x.symbol, x);

    for (const sym of model.symbolList) {
      const tr = document.createElement("tr");
      tr.className = "click-row";
      const valText = this.formatSlotOrValue(sym);
      const refEntry = xrefBySym.get(sym.id);
      const refCount = refEntry ? refEntry.references.length : sym.use.references;
      tr.append(
        el("td", "num", `s${sym.id}`),
        el("td", "mono strong", sym.name),
        el("td", "", SYM_KIND_ZH[sym.kind] || sym.kind),
        el("td", "num", String(sym.level)),
        el("td", "mono", valText),
        el("td", "mono", formatPos(sym.decl)),
        el("td", "num", model.lang === "cminus" ? "-" : String(refCount))
      );
      tr.onclick = () => {
        this.selectSymbol(sym, refEntry, true);
      };
      this.tbody.appendChild(tr);
      this.symRows.set(sym.id, tr);
    }

    if (model.symbolList.length > 0) {
      const first = model.symbolList[0];
      this.selectSymbol(first, xrefBySym.get(first.id), false);
    }
  }

  private formatSlotOrValue(sym: SymbolInfo): string {
    if (sym.kind === "Const" && sym.value !== null) return `=${sym.value}`;
    if (sym.offset !== null && sym.offset !== undefined) {
      if (sym.array && sym.array.dimensions.length > 0) {
        const dims = sym.array.dimensions.map((d) => `[${d.lower}..${d.upper}]`).join("");
        return `off=${sym.offset} ${dims}`;
      }
      return `off=${sym.offset}`;
    }
    if (sym.entry !== null && sym.entry !== undefined) return `entry=${sym.entry}`;
    if (sym.frame_size !== null && sym.frame_size !== undefined) return `frame=${sym.frame_size}`;
    return "-";
  }

  private selectSymbol(sym: SymbolInfo, xref: XrefEntry | undefined, jumpDecl: boolean): void {
    if (this.activeSymId !== null) {
      this.symRows.get(this.activeSymId)?.classList.remove("active");
    }
    this.activeSymId = sym.id;
    this.symRows.get(sym.id)?.classList.add("active");

    if (jumpDecl && this.model && sym.decl && sym.decl.begin.line > 0) {
      this.host.applyLinks(linksFromRange(this.model, sym.decl), true);
      this.host.revealRange(sym.decl);
    }

    clearNode(this.xrefBox);
    const title = el(
      "div",
      "pane-subtitle",
      `交叉引用 · ${sym.name}（${SYM_KIND_ZH[sym.kind] || sym.kind}，层 ${sym.level}）`
    );
    this.xrefBox.appendChild(title);

    if (sym.decl && sym.decl.begin.line > 0) {
      const declBtn = el("button", "xref-chip decl", `声明 @ ${formatPos(sym.decl)}`);
      declBtn.onclick = () => {
        if (this.model) {
          this.host.applyLinks(linksFromRange(this.model, sym.decl), true);
          this.host.revealRange(sym.decl);
        }
      };
      this.xrefBox.appendChild(declBtn);
    }

    if (this.model?.lang === "cminus") {
      this.xrefBox.appendChild(el("div", "sub-meta", "C− 仅输出符号表字段，暂无 xref 引用表。"));
      return;
    }

    const refs = xref?.references || [];
    if (refs.length === 0) {
      this.xrefBox.appendChild(el("div", "sub-meta", "无引用记录"));
      return;
    }

    const list = el("div", "xref-list");
    for (const r of refs) {
      const btn = el(
        "button",
        `xref-chip use-${r.use}`,
        `${USE_ZH[r.use] || r.use} @ ${formatPos(r.range)} (Δ层=${r.level_diff})`
      );
      btn.onclick = () => {
        if (this.model) {
          this.host.applyLinks(linksFromRange(this.model, r.range), true);
          this.host.revealRange(r.range);
        }
      };
      list.appendChild(btn);
    }
    this.xrefBox.appendChild(list);
  }
}
