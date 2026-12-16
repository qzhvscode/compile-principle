/**
 * 程序名：panels/trees.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：面板 3 — 分析树 / AST 视图：支持分析树与 AST 切换、节点折叠/展开、缩放以及点击定位源码。
 */

import { clearNode, el, linksFromRange } from "../model";
import type { AstNode, ParseTreeNode, SourceRange, WorkbenchModel } from "../types";
import { createEmptyTip, formatPos, type PanelHost } from "./common";

type TreeMode = "parse_tree" | "ast";

export class TreesPanel {
  readonly root: HTMLElement;
  private mode: TreeMode = "ast";
  private zoom = 100;
  private btnParse: HTMLButtonElement;
  private btnAst: HTMLButtonElement;
  private zoomLabel: HTMLElement;
  private canvas: HTMLElement;
  private inner: HTMLElement;
  private model: WorkbenchModel | null = null;
  private collapsed = new Set<string>();
  private selectedEl: HTMLElement | null = null;

  constructor(private host: PanelHost) {
    this.root = el("div", "stage-panel trees-panel");

    const bar = el("div", "subbar");
    this.btnAst = el("button", "seg on", "抽象语法树 (AST)");
    this.btnParse = el("button", "seg", "分析树 (Parse Tree)");
    this.btnAst.onclick = () => this.setMode("ast");
    this.btnParse.onclick = () => this.setMode("parse_tree");

    const btnExpand = el("button", "", "全部展开");
    btnExpand.onclick = () => {
      this.collapsed.clear();
      this.draw();
    };
    const btnCollapse = el("button", "", "折叠子树");
    btnCollapse.onclick = () => {
      this.collapseDeep();
      this.draw();
    };
    const btnZoomOut = el("button", "", "−");
    btnZoomOut.title = "缩小";
    btnZoomOut.onclick = () => this.setZoom(this.zoom - 10);
    this.zoomLabel = el("span", "sub-meta", "100%");
    const btnZoomIn = el("button", "", "+");
    btnZoomIn.title = "放大";
    btnZoomIn.onclick = () => this.setZoom(this.zoom + 10);

    bar.append(this.btnAst, this.btnParse, btnExpand, btnCollapse, btnZoomOut, this.zoomLabel, btnZoomIn);

    this.canvas = el("div", "tree-scroll");
    this.inner = el("div", "tree-zoom-inner");
    this.canvas.appendChild(this.inner);
    this.root.append(bar, this.canvas);
  }

  private setMode(mode: TreeMode): void {
    this.mode = mode;
    this.btnAst.className = mode === "ast" ? "seg on" : "seg";
    this.btnParse.className = mode === "parse_tree" ? "seg on" : "seg";
    this.collapsed.clear();
    this.draw();
  }

  private setZoom(next: number): void {
    this.zoom = Math.max(60, Math.min(180, next));
    this.zoomLabel.textContent = `${this.zoom}%`;
    this.inner.style.fontSize = `${(12.5 * this.zoom) / 100}px`;
  }

  private collapseDeep(): void {
    this.collapsed.clear();
    if (!this.model) return;
    if (this.mode === "ast") {
      for (const n of this.model.ast) {
        if (n.parent !== null && n.children.length > 0) this.collapsed.add(`ast:${n.id}`);
      }
    } else {
      for (const n of this.model.parseTree) {
        if (n.parent !== null && n.children.length > 0) this.collapsed.add(`pt:${n.id}`);
      }
    }
  }

  render(model: WorkbenchModel | null): void {
    this.model = model;
    this.collapsed.clear();
    this.selectedEl = null;
    this.draw();
  }

  private draw(): void {
    clearNode(this.inner);
    this.selectedEl = null;
    if (!this.model) {
      this.inner.appendChild(createEmptyTip("编译成功后显示语法树"));
      return;
    }
    if (this.model.lang === "cminus") {
      this.inner.appendChild(createEmptyTip("C− 暂不提供分析树 / AST 视图"));
      return;
    }

    if (this.mode === "ast") {
      if (this.model.ast.length === 0) {
        this.inner.appendChild(createEmptyTip("暂无 AST 数据"));
        return;
      }
      const byId = new Map<number, AstNode>();
      for (const n of this.model.ast) byId.set(n.id, n);
      const root = this.model.ast.find((n) => n.parent === null) ?? this.model.ast[this.model.ast.length - 1];
      this.inner.appendChild(this.renderAstNode(root, byId));
    } else {
      if (this.model.parseTree.length === 0) {
        this.inner.appendChild(createEmptyTip("暂无分析树数据"));
        return;
      }
      const byId = new Map<number, ParseTreeNode>();
      for (const n of this.model.parseTree) byId.set(n.id, n);
      const root = this.model.parseTree.find((n) => n.parent === null) ?? this.model.parseTree[0];
      this.inner.appendChild(this.renderParseNode(root, byId));
    }
  }

  private makeTreeItem(
    key: string,
    hasChildren: boolean,
    badge: string,
    badgeCls: string,
    label: string,
    range: SourceRange | undefined,
    renderChildren: () => HTMLElement[]
  ): HTMLElement {
    const wrap = el("div", "tree-node");
    const header = el("div", "tree-row");
    const isCollapsed = this.collapsed.has(key);

    const toggle = el("button", "tree-toggle", hasChildren ? (isCollapsed ? "▸" : "▾") : "·");
    toggle.disabled = !hasChildren;
    toggle.onclick = (e) => {
      e.stopPropagation();
      if (this.collapsed.has(key)) this.collapsed.delete(key);
      else this.collapsed.add(key);
      this.draw();
    };

    const body = el("span", "tree-label");
    body.append(
      el("span", `tree-badge ${badgeCls}`, badge),
      el("span", "mono", label),
      el("span", "tree-pos", formatPos(range))
    );
    header.onclick = () => {
      if (this.selectedEl) this.selectedEl.classList.remove("selected");
      header.classList.add("selected");
      this.selectedEl = header;
      if (this.model) {
        this.host.applyLinks(linksFromRange(this.model, range), true);
        this.host.revealRange(range);
      }
    };

    header.append(toggle, body);
    wrap.appendChild(header);

    if (hasChildren && !isCollapsed) {
      const kids = el("div", "tree-children");
      for (const child of renderChildren()) kids.appendChild(child);
      wrap.appendChild(kids);
    }
    return wrap;
  }

  private renderAstNode(node: AstNode, byId: Map<number, AstNode>): HTMLElement {
    const labelParts = [node.kind];
    if (node.text) labelParts.push(`"${node.text}"`);
    if (node.sym !== null && node.sym !== undefined) labelParts.push(`[s${node.sym}]`);
    const children = node.children.map((id) => byId.get(id)).filter((x): x is AstNode => Boolean(x));
    return this.makeTreeItem(
      `ast:${node.id}`,
      children.length > 0,
      `#${node.id}`,
      "badge-ast",
      labelParts.join(" "),
      node.range,
      () => children.map((c) => this.renderAstNode(c, byId))
    );
  }

  private renderParseNode(node: ParseTreeNode, byId: Map<number, ParseTreeNode>): HTMLElement {
    let badge: string = node.kind;
    let cls = "badge-rule";
    let label = "";
    if (node.kind === "Rule") {
      badge = "规则";
      label = node.rule || "?";
    } else if (node.kind === "Token") {
      badge = "单词";
      cls = "badge-token";
      label = `${node.token_kind || ""} ${node.lexeme || ""}`.trim();
    } else {
      badge = "动作";
      cls = "badge-action";
      label = node.action || "";
    }
    const children = node.children
      .map((id) => byId.get(id))
      .filter((x): x is ParseTreeNode => Boolean(x));
    return this.makeTreeItem(
      `pt:${node.id}`,
      children.length > 0,
      badge,
      cls,
      label,
      node.range,
      () => children.map((c) => this.renderParseNode(c, byId))
    );
  }
}
