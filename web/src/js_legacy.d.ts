declare module "*.css" {}

declare module "*.txt" {
  const text: string;
  export default text;
}

declare module "*examples.json" {
  const examples: import("./types").ExampleItem[];
  export default examples;
}

declare module "*js/vm.js" {
  export function runProgram(
    code: import("./types").PcodeInstr[],
    inputText: string,
    recordLimit: number,
    withStack: boolean
  ): import("./types").VmRunResult;
  export function compareWithTrace(
    result: import("./types").VmRunResult,
    trace: import("./types").TraceResult
  ): { ok: boolean; checked: number; message: string };
  export function splitInput(text: string): string[];
  export function snapshotSize(snap: import("./types").VmSnapshot): number;
  export const MAX_RECORD_CELLS: number;
}

declare module "*js/text.js" {
  export function byteOffsetToIndex(text: string, offset: number): number;
  export function columnOf(text: string, index: number): number;
}

declare module "*js/stack.js" {
  export interface StackSelectionItem {
    kind: "addr" | "gap";
    addr?: number;
    from?: number;
    to?: number;
    gone?: boolean;
  }
  export interface StackSelection {
    items: StackSelectionItem[];
    addrs: number[];
    gaps: { from: number; to: number; gone: boolean }[];
  }
  export const STACK_ROW_LIMIT: number;
  export const GONE_ROW_LIMIT: number;
  export function selectStackRows(
    snap: import("./types").VmSnapshot,
    live: number,
    mainTop: number
  ): StackSelection;
  export function liveTop(
    frames: import("./types").VmFrame[],
    snap: import("./types").VmSnapshot
  ): number;
  export function mainFrameTop(
    frames: import("./types").VmFrame[],
    snap: import("./types").VmSnapshot
  ): number;
  export function frameTitle(model: import("./types").WorkbenchModel, procId: number): string;
  export function renderStack(
    model: import("./types").WorkbenchModel,
    snap: import("./types").VmSnapshot,
    table: HTMLTableElement,
    svg: SVGSVGElement
  ): Record<number, HTMLTableRowElement>;
  export function renderFrames(
    model: import("./types").WorkbenchModel,
    snap: import("./types").VmSnapshot,
    box: HTMLElement
  ): void;
}

declare module "*pl0_wasm.js" {
  export interface EmscriptenModule {
    callMain(args: string[]): number;
    FS: {
      init(
        input?: () => number | null,
        output?: (ch: number | null) => void,
        error?: (ch: number | null) => void
      ): void;
      writeFile(path: string, data: string | Uint8Array): void;
    };
  }
  export default function createPl0(opts?: Record<string, unknown>): Promise<EmscriptenModule>;
}
