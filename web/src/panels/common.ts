/**
 * 程序名：panels/common.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：定义 11 个教学阶段面板共享的宿主回调接口与 DOM 滚动辅助工具。
 */

import type { CompilerService } from "../compiler";
import type {
  CompileProfile,
  LinkSelection,
  SourceRange,
  VmRunResult,
  VmSnapshot,
  WorkbenchModel,
} from "../types";

export interface PanelHost {
  getModel: () => WorkbenchModel | null;
  getRun: () => VmRunResult | null;
  getCurrentStep: () => number;
  getProfile: () => CompileProfile;
  getCompiler: () => CompilerService;
  applyLinks: (links: LinkSelection, scroll?: boolean) => void;
  revealRange: (range: SourceRange | undefined) => void;
  revealLine: (line: number) => void;
}

export function scrollChildIntoView(box: HTMLElement, row: HTMLElement): void {
  if (!box.clientHeight) return;
  const top = row.offsetTop;
  if (top < box.scrollTop + 24 || top > box.scrollTop + box.clientHeight - 28) {
    box.scrollTop = Math.max(0, top - box.clientHeight / 3);
  }
}

export function createEmptyTip(text: string): HTMLElement {
  const div = document.createElement("div");
  div.className = "empty-tip";
  div.textContent = text;
  return div;
}

export function formatPos(range: SourceRange | undefined): string {
  if (!range || !range.begin || range.begin.line <= 0) return "-";
  return `${range.begin.line}:${range.begin.col}`;
}

export type SnapConsumer = (model: WorkbenchModel, snap: VmSnapshot) => void;
