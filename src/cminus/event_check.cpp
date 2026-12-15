#include "event_check.hpp"

#include <algorithm>
#include <utility>

namespace pl0::cminus {
namespace {
using Kind = grammar::Symbol::Kind;

bool same_pos(SourcePos a, SourcePos b) {
  return a.line == b.line && a.col == b.col && a.offset == b.offset;
}

bool same_range(SourceRange a, SourceRange b) {
  return a.file == b.file && same_pos(a.begin, b.begin) && same_pos(a.end, b.end);
}

bool matches(const grammar::Symbol& symbol, Kind kind, std::uint16_t id) {
  if (symbol.kind != kind) return false;
  switch (kind) {
    case Kind::Terminal: return symbol.id == id;
    case Kind::Nonterminal: return event_rule(symbol.id) == id;
    case Kind::Action: return cm_action_name(static_cast<CmActionId>(id)).substr(1) == symbol.text;
  }
  return false;
}
}  // namespace

void EventCheck::reject(SourceRange range, std::string message) {
  violations_.push_back({range, std::move(message)});
}

void EventCheck::consume(Kind kind, std::uint16_t id, SourceRange range) {
  auto& frame = stack_.back();
  auto kept = frame.candidates.begin();
  for (auto candidate : frame.candidates) {
    const auto& rhs = candidate.production->rhs;
    if (frame.recovered) {
      while (candidate.cursor < rhs.size() && !matches(rhs[candidate.cursor], kind, id)) {
        ++candidate.cursor;
      }
    }
    if (candidate.cursor < rhs.size() && matches(rhs[candidate.cursor], kind, id)) {
      ++candidate.cursor;
      *kept++ = candidate;
    }
  }
  frame.candidates.erase(kept, frame.candidates.end());
  if (frame.candidates.empty()) reject(range, "事件与当前产生式右部不匹配");
}

void EventCheck::verify_pending_enters(SourceRange next) {
  for (const auto& entry : pending_enters_) {
    if (entry.file != next.file || !same_pos(entry.begin, next.begin)) {
      reject(entry, "Enter 锚点不是超前词起点");
    }
  }
  pending_enters_.clear();
}

void EventCheck::on_event(const Event& event) {
  const auto range = event.range;
  const auto kind = event.kind;
  if (finished_) {
    reject(range, "校验结束后仍有事件");
    return;
  }
  if (range.begin.line == 0 || range.begin.col == 0 || range.end.line == 0 ||
      range.end.col == 0 || range.begin.offset > range.end.offset ||
      ((kind == EventKind::Enter || kind == EventKind::Exit || kind == EventKind::Action) &&
       !same_pos(range.begin, range.end))) {
    reject(range, "事件区间无效");
  }
  if (kind != EventKind::Token && event.token) reject(range, "非 Token 事件携带了单词");
  if (kind != EventKind::Enter && stack_.empty()) {
    reject(range, "根产生式之外的事件");
    return;
  }
  switch (kind) {
    case EventKind::Enter: {
      if (stack_.empty()) {
        if (roots_ != 0 || event.id != event_rule(cminus_grammar().start())) {
          reject(range, "根必须是唯一的 Program");
        }
      } else {
        consume(Kind::Nonterminal, event.id, range);
      }
      if (last_token_ && (range.file != last_token_->file ||
                         range.begin.offset < last_token_->end.offset)) {
        reject(range, "Enter 锚点早于上一个 Token 末尾");
      }
      Frame frame{event.id, range, tokens_, {}};
      for (const auto& production : cminus_grammar().productions()) {
        if (event_rule(production.lhs) == event.id) frame.candidates.push_back({&production});
      }
      if (frame.candidates.empty()) reject(range, "Enter 的规则编号无效");
      stack_.push_back(std::move(frame));
      pending_enters_.push_back(range);
      break;
    }
    case EventKind::Exit: {
      const auto& frame = stack_.back();
      if (event.id != frame.id) {
        reject(range, "Exit 与栈顶 Enter 编号不一致");
        return;
      }
      if (!frame.recovered && std::ranges::none_of(frame.candidates, [](const auto& candidate) {
            return candidate.cursor == candidate.production->rhs.size();
          })) reject(range, "Exit 前产生式仍有缺项");
      const auto want = tokens_ == frame.tokens_before ? frame.entry.begin : last_token_->end;
      if (range.file != frame.entry.file || !same_pos(range.begin, want)) {
        reject(range, "Exit 锚点不是本规则终点");
      }
      stack_.pop_back();
      if (stack_.empty()) ++roots_;
      break;
    }
    case EventKind::Token: {
      if (!event.token || event.id != 0 || !same_range(event.token->range, range)) {
        reject(range, "Token 内容或区间无效");
        return;
      }
      verify_pending_enters(range);
      if (last_token_ && (last_token_->file != range.file ||
                         last_token_->end.offset > range.begin.offset)) {
        reject(range, "Token 区间倒序或重叠");
      }
      consume(Kind::Terminal, static_cast<std::uint16_t>(event.token->kind), range);
      last_token_ = range;
      ++tokens_;
      break;
    }
    case EventKind::Action: {
      const auto expected = last_token_ ? last_token_->end : stack_.front().entry.begin;
      if (range.file != stack_.front().entry.file || !same_pos(range.begin, expected)) {
        reject(range, "Action 锚点不是上一真实单词终点");
      }
      consume(Kind::Action, event.id, range);
      break;
    }
    case EventKind::Error:
      if (event.id < 2000 || event.id >= 3000) reject(range, "Error 事件须使用语法错误编号");
      verify_pending_enters(range);
      for (auto& frame : stack_) frame.recovered = true;
      break;
  }
}

const std::vector<EventViolation>& EventCheck::finish() {
  if (!finished_) {
    if (!stack_.empty()) reject(stack_.back().entry, "存在未匹配的 Enter");
    if (roots_ != 1) reject({}, "必须完成一次 Program");
    if (!pending_enters_.empty()) reject(pending_enters_.front(), "Enter 缺少后续超前词");
    finished_ = true;
  }
  return violations_;
}

}  // namespace pl0::cminus
