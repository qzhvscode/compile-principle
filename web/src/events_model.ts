/**
 * 程序名：events_model.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：由规范解析事件流（Enter / Exit / Token / Action / Error）还原每一步的规则栈状态，
 *       供「规范事件与规则栈」面板回放以及自动化测试验证。
 */

import type { EventItem, TokenItem } from "./types";

/** 严格对应 include/pl0/event.hpp 中的 NontermId 枚举顺序（下标 0 保留）。 */
export const NONTERM_NAMES: readonly string[] = [
  "?",
  "Prog",
  "Block",
  "ConstOpt",
  "ConstItem",
  "ConstTail",
  "VarOpt",
  "VarItem",
  "VarTail",
  "ProcOpt",
  "ProcItem",
  "ProcTail",
  "FormalOpt",
  "FormalItem",
  "FormalTail",
  "Body",
  "StatementTail",
  "Statement",
  "ElseOpt",
  "ActualOpt",
  "ActualItem",
  "ActualTail",
  "ReadItem",
  "ReadTail",
  "WriteItem",
  "WriteTail",
  "Condition",
  "RelOp",
  "Exp",
  "SignOpt",
  "AddTail",
  "AddOp",
  "Term",
  "MulTail",
  "MulOp",
  "Factor",
];

/** 严格对应 include/pl0/event.hpp 中的 ActionId 枚举顺序（下标 0 保留）。 */
export const ACTION_NAMES: readonly string[] = [
  "?",
  "@program_begin",
  "@program_end",
  "@declare_const",
  "@declare_var",
  "@proc_begin",
  "@declare_param",
  "@block_ready",
  "@proc_end",
  "@assign",
  "@if_then",
  "@if_else",
  "@if_end",
  "@while_head",
  "@while_do",
  "@while_end",
  "@argument",
  "@call",
  "@read",
  "@write",
  "@compare",
  "@test_odd",
  "@apply_sign",
  "@additive",
  "@multiplicative",
  "@load_name",
  "@load_integer",
];

export interface RuleStackFrame {
  id: number;
  name: string;
  enterSeq: number;
}

export interface EventStep {
  seq: number;
  event: EventItem;
  label: string;
  detail: string;
  stackAfter: RuleStackFrame[];
  depthBefore: number;
  depthAfter: number;
}

export function eventNameOf(ev: EventItem, tokens: TokenItem[]): { label: string; detail: string } {
  if (ev.kind === "Enter" || ev.kind === "Exit") {
    const name = NONTERM_NAMES[ev.id] ?? `Nonterm#${ev.id}`;
    return {
      label: name,
      detail: ev.kind === "Enter" ? `进入规则 ${name}` : `退出规则 ${name}`,
    };
  }
  if (ev.kind === "Action") {
    const name = ACTION_NAMES[ev.id] ?? `@action_${ev.id}`;
    return { label: name, detail: `触发语义动作 ${name}` };
  }
  if (ev.kind === "Token") {
    const tok = ev.token !== null ? tokens[ev.token] : undefined;
    const lex = tok ? (tok.lexeme || tok.name) : `#${ev.token ?? "?"}`;
    const kindName = tok ? tok.name : "";
    return {
      label: lex,
      detail: tok ? `消费单词 ${kindName} (${tok.lexeme || "EOF"})` : "消费单词",
    };
  }
  return { label: `E${ev.id}`, detail: `语法错误恢复 E${ev.id}` };
}

/** 顺序重放 Enter/Exit 事件，返回每一步执行后的规则栈快照与最终栈状态。 */
export function buildRuleStackTrace(
  events: EventItem[],
  tokens: TokenItem[]
): { steps: EventStep[]; finalStack: RuleStackFrame[]; balanced: boolean } {
  const stack: RuleStackFrame[] = [];
  const steps: EventStep[] = [];
  let balanced = true;

  for (let i = 0; i < events.length; i++) {
    const ev = events[i];
    const depthBefore = stack.length;
    const { label, detail } = eventNameOf(ev, tokens);

    if (ev.kind === "Enter") {
      stack.push({ id: ev.id, name: label, enterSeq: ev.seq });
    } else if (ev.kind === "Exit") {
      if (stack.length > 0 && stack[stack.length - 1].id === ev.id) {
        stack.pop();
      } else {
        balanced = false;
        // 尽量从栈顶向下匹配以保持鲁棒
        let popped = false;
        for (let k = stack.length - 1; k >= 0; k--) {
          if (stack[k].id === ev.id) {
            stack.splice(k);
            popped = true;
            break;
          }
        }
        if (!popped && stack.length > 0) stack.pop();
      }
    }

    steps.push({
      seq: ev.seq,
      event: ev,
      label,
      detail,
      stackAfter: stack.slice(),
      depthBefore,
      depthAfter: stack.length,
    });
  }

  if (stack.length !== 0) balanced = false;
  return { steps, finalStack: stack.slice(), balanced };
}
