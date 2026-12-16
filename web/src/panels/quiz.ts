/**
 * 程序名：panels/quiz.ts
 * 所属模块：编译工作台（C 负责）
 * 功能：面板 11 — 答辩自测（调用 WASM 版 pl0 quiz --json 出题，按 single / multiple /
 *       sequence / integer / text 五种真实题型渲染作答控件，调用 --grade 判题并统计正确率）。
 */

import { clearNode, el, linksFromRange } from "../model";
import type {
  GradeVerdict,
  QuizAnswerForm,
  QuizPayload,
  QuizQuestion,
  WorkbenchModel,
} from "../types";
import { createEmptyTip, type PanelHost } from "./common";

const TOPICS: [string, string][] = [
  ["all", "全部题型"],
  ["frame", "活动记录与层差"],
  ["backpatch", "回填目标与顺序"],
  ["postfix", "后缀表达式"],
  ["triples", "三元式"],
  ["indirect_order", "间接三元式"],
  ["semantic_rule", "语义规则"],
  ["attribute_value", "属性值计算"],
  ["attribute_dependency", "属性依赖"],
  ["explain_chain", "溯源链"],
];

/**
 * 纯函数：将界面作答输入规范化为提交给 `pl0 quiz --grade` 的 string[]。
 * - single：取首个非空选中 id，返回 [id] 或 []；
 * - multiple：返回全部去重非空选中 id 数组（顺序不限）；
 * - sequence：按空白、英文逗号或中文逗号（/[\s,，]+/）拆分，过滤空串；
 * - integer / text：整串 trim 后作为单项数组 [value]（保留 postfix 内部空格，绝不按空格拆分）。
 */
export function normalizeQuizAnswerForGrade(
  form: QuizAnswerForm,
  input: string | readonly string[]
): string[] {
  if (form === "single") {
    const items = Array.isArray(input) ? input : [input];
    for (const raw of items) {
      const val = String(raw).trim();
      if (val) return [val];
    }
    return [];
  }
  if (form === "multiple") {
    const items = Array.isArray(input) ? input : String(input).split(/[\s,，]+/);
    const seen = new Set<string>();
    const out: string[] = [];
    for (const raw of items) {
      const val = String(raw).trim();
      if (val && !seen.has(val)) {
        seen.add(val);
        out.push(val);
      }
    }
    return out;
  }
  if (form === "sequence") {
    const text = Array.isArray(input) ? input.join(" ") : String(input);
    return text
      .trim()
      .split(/[\s,，]+/)
      .map((s) => s.trim())
      .filter((s) => s.length > 0);
  }
  // integer / text：保持整串原貌（如 postfix "r r k * :="），只做首尾 trim
  const singleText = Array.isArray(input) ? input.join(" ") : String(input);
  const trimmed = singleText.trim();
  return trimmed ? [trimmed] : [];
}

/** 构造整卷提交给 `--grade` 的作答映射对象。 */
export function buildGradeSubmission(
  questions: readonly Pick<QuizQuestion, "id" | "form">[],
  answers: ReadonlyMap<string, readonly string[]> | Record<string, string | readonly string[]>
): Record<string, string[]> {
  const out: Record<string, string[]> = {};
  const isMap = answers instanceof Map;
  for (const q of questions) {
    const raw = isMap
      ? ((answers as ReadonlyMap<string, readonly string[]>).get(q.id) ?? [])
      : ((answers as Record<string, string | readonly string[]>)[q.id] ?? []);
    out[q.id] = normalizeQuizAnswerForGrade(q.form, raw);
  }
  return out;
}

export class QuizPanel {
  readonly root: HTMLElement;
  private topicSelect: HTMLSelectElement;
  private countSelect: HTMLSelectElement;
  private seedInput: HTMLInputElement;
  private btnGen: HTMLButtonElement;
  private btnGrade: HTMLButtonElement;
  private summaryBox: HTMLElement;
  private body: HTMLElement;
  private model: WorkbenchModel | null = null;
  private quiz: QuizPayload | null = null;
  private currentSeed = 1;
  private currentCount = 5;
  private currentTopic = "all";
  private answers = new Map<string, string[]>();
  private rawTextInputs = new Map<string, string>();
  private verdicts = new Map<string, GradeVerdict>();
  private quizReq = 0;

  constructor(private host: PanelHost) {
    this.root = el("div", "stage-panel quiz-panel");

    const bar = el("div", "subbar");
    this.topicSelect = document.createElement("select");
    for (const [val, label] of TOPICS) {
      const opt = document.createElement("option");
      opt.value = val;
      opt.textContent = label;
      this.topicSelect.appendChild(opt);
    }

    this.countSelect = document.createElement("select");
    for (const n of [3, 5, 8, 10]) {
      const opt = document.createElement("option");
      opt.value = String(n);
      opt.textContent = `${n} 题`;
      if (n === 5) opt.selected = true;
      this.countSelect.appendChild(opt);
    }

    const seedLabel = el("label", "inline-label", "种子 ");
    this.seedInput = document.createElement("input");
    this.seedInput.type = "number";
    this.seedInput.value = "1";
    this.seedInput.min = "1";
    this.seedInput.style.width = "64px";
    seedLabel.appendChild(this.seedInput);

    this.btnGen = el("button", "primary", "生成自测题");
    this.btnGen.onclick = () => void this.generate(false);

    const btnRandom = el("button", "", "换一组");
    btnRandom.onclick = () => {
      this.seedInput.value = String((Number(this.seedInput.value) || 1) + 1);
      void this.generate(false);
    };

    this.btnGrade = el("button", "", "交卷判题");
    this.btnGrade.disabled = true;
    this.btnGrade.onclick = () => void this.grade();

    bar.append(this.topicSelect, this.countSelect, seedLabel, this.btnGen, btnRandom, this.btnGrade);

    this.summaryBox = el("div", "quiz-summary");
    this.body = el("div", "list-scroll quiz-body");
    this.root.append(bar, this.summaryBox, this.body);
  }

  onModelChanged(model: WorkbenchModel | null): void {
    // 递增请求号，确保之前在途的出题或判题返回结果被严格丢弃，不串入新源码
    this.quizReq++;
    this.model = model;
    this.quiz = null;
    this.answers.clear();
    this.rawTextInputs.clear();
    this.verdicts.clear();
    this.btnGrade.disabled = true;
    this.summaryBox.textContent = "";
    clearNode(this.body);

    if (!model) {
      this.btnGen.disabled = true;
      this.body.appendChild(createEmptyTip("先编译一段合法的 PL/0 程序，即可基于当前源码自动出题。"));
      return;
    }
    if (model.lang === "cminus") {
      this.btnGen.disabled = true;
      this.body.appendChild(createEmptyTip("C− 暂不提供答辩自测视图。"));
      return;
    }
    this.btnGen.disabled = false;
    this.body.appendChild(createEmptyTip("点击上方「生成自测题」，依据当前 PL/0 源码与档位出题并在线判分。"));
  }

  private async generate(keepAnswers: boolean): Promise<void> {
    if (!this.model || this.model.lang !== "pl0") return;
    const req = ++this.quizReq;
    this.currentSeed = Math.max(1, Number(this.seedInput.value) || 1);
    this.currentCount = Number(this.countSelect.value) || 5;
    this.currentTopic = this.topicSelect.value || "all";
    this.summaryBox.textContent = "正在生成试题……";
    this.btnGrade.disabled = true;

    const res = await this.host.getCompiler().generateQuiz({
      source: this.model.source,
      profile: this.host.getProfile(),
      seed: this.currentSeed,
      count: this.currentCount,
      topic: this.currentTopic,
    });
    if (req !== this.quizReq) return;

    if (!res.ok || !res.payload) {
      this.quiz = null;
      this.summaryBox.textContent = "";
      clearNode(this.body);
      this.body.appendChild(createEmptyTip(res.error || "生成自测题失败"));
      return;
    }

    this.quiz = res.payload;
    if (!keepAnswers) {
      this.answers.clear();
      this.rawTextInputs.clear();
    }
    this.verdicts.clear();
    const qCount = this.quiz.quiz.questions.length;
    this.btnGrade.disabled = qCount === 0;
    this.summaryBox.textContent =
      qCount > 0
        ? `已生成 ${qCount} 道题（档位 ${this.quiz.profile} · 种子 ${this.quiz.quiz.seed}），作答后点击「交卷判题」。`
        : "当前程序和题型下暂无可用题目，请尝试切换「全部题型」或示例程序。";
    this.drawQuestions();
  }

  private async grade(): Promise<void> {
    if (!this.model || !this.quiz) return;
    const req = ++this.quizReq;
    const ansObj = buildGradeSubmission(this.quiz.quiz.questions, this.answers);

    this.summaryBox.textContent = "正在判题……";
    const res = await this.host.getCompiler().gradeQuiz({
      source: this.model.source,
      profile: this.quiz.profile,
      seed: this.currentSeed,
      count: this.currentCount,
      topic: this.currentTopic,
      answers: ansObj,
    });
    if (req !== this.quizReq) return;

    if (!res.ok || !res.payload) {
      this.summaryBox.textContent = "判题失败：" + (res.error || "未知错误");
      return;
    }

    this.verdicts.clear();
    let okCount = 0;
    for (const v of res.payload.grade) {
      this.verdicts.set(v.question, v);
      if (v.correct) okCount++;
    }
    const total = res.payload.grade.length;
    const rate = total > 0 ? Math.round((okCount / total) * 100) : 0;
    this.summaryBox.textContent = `判题完成：正确 ${okCount} / ${total}，正确率 ${rate}%`;
    this.drawQuestions();
  }

  private drawQuestions(): void {
    clearNode(this.body);
    if (!this.quiz || this.quiz.quiz.questions.length === 0) return;

    this.quiz.quiz.questions.forEach((q, idx) => {
      this.body.appendChild(this.renderQuestionCard(q, idx));
    });
  }

  private formBadge(form: QuizAnswerForm): string {
    if (form === "single") return "单选";
    if (form === "multiple") return "多选";
    if (form === "sequence") return "顺序";
    if (form === "integer") return "整数";
    return "文本";
  }

  private renderQuestionCard(q: QuizQuestion, idx: number): HTMLElement {
    const verdict = this.verdicts.get(q.id);
    const card = el(
      "div",
      verdict ? (verdict.correct ? "quiz-card ok" : "quiz-card bad") : "quiz-card"
    );
    card.dataset.questionId = q.id;
    card.dataset.questionForm = q.form;
    card.dataset.questionKind = q.kind;

    const head = el("div", "quiz-head");
    head.append(
      el("span", "quiz-num", `第 ${idx + 1} 题`),
      el("span", "quiz-tag", `${q.chapter} · ${q.kind} · ${this.formBadge(q.form)}`),
      el("span", "sub-meta", `ID: ${q.id}`)
    );
    card.appendChild(head);
    card.appendChild(el("div", "quiz-prompt", q.prompt));

    if (q.excerpt) {
      card.appendChild(el("pre", "quiz-excerpt mono", q.excerpt));
    }

    if (q.form === "single") {
      const box = el("div", "quiz-choices");
      const current = (this.answers.get(q.id) || [])[0] || "";
      for (const c of q.choices) {
        const lbl = el("label", current === c.id ? "quiz-choice chosen" : "quiz-choice");
        const radio = document.createElement("input");
        radio.type = "radio";
        radio.name = `quiz-${q.id}`;
        radio.value = c.id;
        radio.checked = current === c.id;
        radio.onchange = () => {
          this.answers.set(q.id, normalizeQuizAnswerForGrade("single", [c.id]));
          for (const sib of Array.from(box.children)) sib.classList.remove("chosen");
          lbl.classList.add("chosen");
        };
        lbl.append(radio, el("span", "mono", `${c.id}. ${c.text}`));
        box.appendChild(lbl);
      }
      card.appendChild(box);
    } else if (q.form === "multiple") {
      const box = el("div", "quiz-choices");
      const selected = new Set(this.answers.get(q.id) || []);
      for (const c of q.choices) {
        const lbl = el("label", selected.has(c.id) ? "quiz-choice chosen" : "quiz-choice");
        const cb = document.createElement("input");
        cb.type = "checkbox";
        cb.name = `quiz-${q.id}`;
        cb.value = c.id;
        cb.checked = selected.has(c.id);
        cb.onchange = () => {
          if (cb.checked) selected.add(c.id);
          else selected.delete(c.id);
          const ordered = q.choices.map((ch) => ch.id).filter((id) => selected.has(id));
          this.answers.set(q.id, normalizeQuizAnswerForGrade("multiple", ordered));
          lbl.classList.toggle("chosen", cb.checked);
        };
        lbl.append(cb, el("span", "mono", `${c.id}. ${c.text}`));
        box.appendChild(lbl);
      }
      card.appendChild(box);
    } else if (q.form === "sequence") {
      if (q.choices && q.choices.length > 0) {
        const refList = el("div", "quiz-seq-choices");
        for (const c of q.choices) {
          refList.appendChild(el("div", "quiz-seq-item mono", `${c.id}. ${c.text}`));
        }
        card.appendChild(refList);
      }
      const input = document.createElement("input");
      input.type = "text";
      input.className = "quiz-input mono";
      input.placeholder = "按顺序填写，用空格或逗号分隔（例如：C A B 或 0, 1, 2）";
      input.value = this.rawTextInputs.get(q.id) ?? (this.answers.get(q.id) || []).join(" ");
      input.oninput = () => {
        this.rawTextInputs.set(q.id, input.value);
        this.answers.set(q.id, normalizeQuizAnswerForGrade("sequence", input.value));
      };
      card.appendChild(input);
    } else {
      // integer / text：单行文本框，整串 trim 后作为单项数组提交
      const input = document.createElement("input");
      input.type = "text";
      input.className = "quiz-input mono";
      input.placeholder =
        q.form === "integer"
          ? "请输入整数答案"
          : "请输入完整文本答案（如后缀表达式 r r k * :=，内部空格按原样保留）";
      input.value = this.rawTextInputs.get(q.id) ?? (this.answers.get(q.id) || [])[0] ?? "";
      input.oninput = () => {
        this.rawTextInputs.set(q.id, input.value);
        this.answers.set(q.id, normalizeQuizAnswerForGrade(q.form, input.value));
      };
      card.appendChild(input);
    }

    if (q.evidence.length > 0) {
      const evRow = el("div", "quiz-ev-row");
      for (const ev of q.evidence) {
        if (ev.ranges.length > 0) {
          const btn = el("button", "xref-chip", `定位源码 (${ev.view})`);
          btn.onclick = () => {
            if (this.model) {
              this.host.applyLinks(linksFromRange(this.model, ev.ranges[0]), true);
              this.host.revealRange(ev.ranges[0]);
            }
          };
          evRow.appendChild(btn);
        }
      }
      if (evRow.childNodes.length > 0) card.appendChild(evRow);
    }

    if (verdict) {
      const fb = el("div", verdict.correct ? "quiz-fb ok" : "quiz-fb bad");
      const expectedText =
        q.form === "sequence"
          ? verdict.expected.join(" → ")
          : q.form === "multiple"
            ? verdict.expected.join(", ")
            : verdict.expected.join(" ");
      fb.appendChild(
        el(
          "div",
          "strong",
          verdict.correct ? "✔ 回答正确" : `✘ 回答错误（标准答案：${expectedText}）`
        )
      );
      if (verdict.explanation) {
        fb.appendChild(el("div", "", verdict.explanation));
      }
      card.appendChild(fb);
    }

    return card;
  }
}
