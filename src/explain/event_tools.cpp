#include "event_tools.hpp"

#include <algorithm>
#include <iterator>
#include <locale>
#include <utility>

#include "../lex/lexer.hpp"
#include "../lex/name_table.hpp"

namespace pl0::explain {
namespace {

using E = EventKind;
using N = NontermId;
using A = ActionId;
using K = TokenKind;

constexpr EventSlot n(N id) {
  return {E::Enter, static_cast<std::uint16_t>(id)};
}
constexpr EventSlot a(A id) {
  return {E::Action, static_cast<std::uint16_t>(id)};
}
constexpr EventSlot t(K id) {
  return {E::Token, static_cast<std::uint16_t>(id)};
}

template <typename... Slots>
constexpr EventProduction rule(N lhs, Slots... slots) {
  return {lhs, {slots...}, sizeof...(Slots)};
}

// grammar/pl0.grammar 的直接右部，保留动作位置、候选式顺序和空产生式。
// 测试逐条从文法文件读取并对比这一表。
constexpr EventProduction kProductions[] = {
    rule(N::Prog, t(K::KwProgram), t(K::Ident), a(A::ProgramBegin), t(K::Semicolon), n(N::Block),
         t(K::Eof), a(A::ProgramEnd)),
    rule(N::Block, n(N::ConstOpt), n(N::VarOpt), n(N::ProcOpt), a(A::BlockReady), n(N::Body)),
    rule(N::ConstOpt, t(K::KwConst), n(N::ConstItem), n(N::ConstTail)),
    rule(N::ConstOpt),
    rule(N::ConstItem, t(K::Ident), t(K::Assign), t(K::Integer), a(A::DeclareConst)),
    rule(N::ConstTail, t(K::Comma), n(N::ConstItem), n(N::ConstTail)),
    rule(N::ConstTail),
    rule(N::VarOpt, t(K::KwVar), n(N::VarItem), n(N::VarTail)),
    rule(N::VarOpt),
    rule(N::VarItem, t(K::Ident), a(A::DeclareVar)),
    rule(N::VarTail, t(K::Comma), n(N::VarItem), n(N::VarTail)),
    rule(N::VarTail),
    rule(N::ProcOpt, n(N::ProcItem), n(N::ProcTail)),
    rule(N::ProcOpt),
    rule(N::ProcItem, t(K::KwProcedure), t(K::Ident), a(A::ProcBegin), t(K::LParen),
         n(N::FormalOpt), t(K::RParen), t(K::Semicolon), n(N::Block), a(A::ProcEnd)),
    rule(N::ProcTail, t(K::Semicolon), n(N::ProcItem), n(N::ProcTail)),
    rule(N::ProcTail),
    rule(N::FormalOpt, n(N::FormalItem), n(N::FormalTail)),
    rule(N::FormalOpt),
    rule(N::FormalItem, t(K::Ident), a(A::DeclareParam)),
    rule(N::FormalTail, t(K::Comma), n(N::FormalItem), n(N::FormalTail)),
    rule(N::FormalTail),
    rule(N::Body, t(K::KwBegin), n(N::Statement), n(N::StatementTail), t(K::KwEnd)),
    rule(N::StatementTail, t(K::Semicolon), n(N::Statement), n(N::StatementTail)),
    rule(N::StatementTail),
    rule(N::Statement, t(K::Ident), t(K::Assign), n(N::Exp), a(A::Assign)),
    rule(N::Statement, t(K::KwIf), n(N::Condition), t(K::KwThen), a(A::IfThen), n(N::Statement),
         n(N::ElseOpt), a(A::IfEnd)),
    rule(N::Statement, t(K::KwWhile), a(A::WhileHead), n(N::Condition), t(K::KwDo), a(A::WhileDo),
         n(N::Statement), a(A::WhileEnd)),
    rule(N::Statement, t(K::KwCall), t(K::Ident), n(N::ActualOpt), a(A::Call)),
    rule(N::Statement, n(N::Body)),
    rule(N::Statement, t(K::KwRead), t(K::LParen), n(N::ReadItem), n(N::ReadTail), t(K::RParen)),
    rule(N::Statement, t(K::KwWrite), t(K::LParen), n(N::WriteItem), n(N::WriteTail), t(K::RParen)),
    rule(N::ElseOpt, t(K::KwElse), a(A::IfElse), n(N::Statement)),
    rule(N::ElseOpt),
    rule(N::ActualOpt, t(K::LParen), n(N::ActualItem), n(N::ActualTail), t(K::RParen)),
    rule(N::ActualOpt),
    rule(N::ActualItem, n(N::Exp), a(A::Argument)),
    rule(N::ActualTail, t(K::Comma), n(N::ActualItem), n(N::ActualTail)),
    rule(N::ActualTail),
    rule(N::ReadItem, t(K::Ident), a(A::Read)),
    rule(N::ReadTail, t(K::Comma), n(N::ReadItem), n(N::ReadTail)),
    rule(N::ReadTail),
    rule(N::WriteItem, n(N::Exp), a(A::Write)),
    rule(N::WriteTail, t(K::Comma), n(N::WriteItem), n(N::WriteTail)),
    rule(N::WriteTail),
    rule(N::Condition, n(N::Exp), n(N::RelOp), n(N::Exp), a(A::Compare)),
    rule(N::Condition, t(K::KwOdd), n(N::Exp), a(A::TestOdd)),
    rule(N::RelOp, t(K::Eq)),
    rule(N::RelOp, t(K::Ne)),
    rule(N::RelOp, t(K::Lt)),
    rule(N::RelOp, t(K::Le)),
    rule(N::RelOp, t(K::Gt)),
    rule(N::RelOp, t(K::Ge)),
    rule(N::Exp, n(N::SignOpt), n(N::Term), a(A::ApplySign), n(N::AddTail)),
    rule(N::SignOpt, t(K::Plus)),
    rule(N::SignOpt, t(K::Minus)),
    rule(N::SignOpt),
    rule(N::AddTail, n(N::AddOp), n(N::Term), a(A::Additive), n(N::AddTail)),
    rule(N::AddTail),
    rule(N::AddOp, t(K::Plus)),
    rule(N::AddOp, t(K::Minus)),
    rule(N::Term, n(N::Factor), n(N::MulTail)),
    rule(N::MulTail, n(N::MulOp), n(N::Factor), a(A::Multiplicative), n(N::MulTail)),
    rule(N::MulTail),
    rule(N::MulOp, t(K::Star)),
    rule(N::MulOp, t(K::Slash)),
    rule(N::Factor, t(K::Ident), a(A::LoadName)),
    rule(N::Factor, t(K::Integer), a(A::LoadInteger)),
    rule(N::Factor, t(K::LParen), n(N::Exp), t(K::RParen)),
};

static_assert(std::ranges::is_sorted(kProductions, {}, &EventProduction::lhs));

constexpr auto kActionHosts = [] {
  std::array<N, static_cast<std::size_t>(A::Count_)> hosts{};
  for (const auto& production : kProductions) {
    for (std::size_t i = 0; i < production.size; ++i) {
      const auto slot = production.rhs[i];
      if (slot.kind == E::Action) hosts[slot.id] = production.lhs;
    }
  }
  return hosts;
}();

bool equal_pos(SourcePos a, SourcePos b) {
  return a.offset == b.offset && a.line == b.line && a.col == b.col;
}

bool equal_range(SourceRange a, SourceRange b) {
  return a.file == b.file && equal_pos(a.begin, b.begin) && equal_pos(a.end, b.end);
}

void print_pos(std::ostream& out, SourcePos p) {
  out << p.line << ':' << p.col;
}

void print_range(std::ostream& out, SourceRange r) {
  print_pos(out, r.begin);
  out << '-';
  print_pos(out, r.end);
}

void print_name(std::ostream& out, std::string_view text) {
  constexpr std::string_view hex = "0123456789abcdef";
  for (unsigned char ch : text) {
    if (ch == '\\')
      out << "\\\\";
    else if (ch <= ' ' || ch == 127)
      out << "\\x" << hex[ch >> 4] << hex[ch & 15];
    else
      out << static_cast<char>(ch);
  }
}

void print_action(std::ostream& out, A id) {
  bool upper = true;
  for (char ch : action_name(id)) {
    if (ch == '@' || ch == '_')
      upper = true;
    else {
      if (upper && ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
      out << ch;
      upper = false;
    }
  }
}

class IgnoreLexDiagnostics final : public DiagSink {
 public:
  void report(Diag) override {}
};

}  // namespace

std::span<const EventProduction> event_productions() noexcept {
  return kProductions;
}

NontermId action_host(ActionId action) noexcept {
  const auto index = static_cast<std::size_t>(action);
  return index < kActionHosts.size() ? kActionHosts[index] : N{};
}

EventRecorder::EventRecorder(EventSink* next, TokenIndex token_index)
    : next_(next), token_index_(std::move(token_index)) {
  text_.imbue(std::locale::classic());
}

// 契约 §4：在回调内读取临时 Token 指针，输出一行基准文本，再透传原事件。
void EventRecorder::on_event(const Event& event) {
  const auto token = event.kind == E::Token && event.token && token_index_
                         ? token_index_(*event.token)
                         : std::nullopt;
  events_.push_back({event.kind, event.id, event.range, event.prov, token});
  switch (event.kind) {
    case E::Enter: text_ << "ENTER " << nonterm_name(static_cast<N>(event.id)); break;
    case E::Exit: text_ << "EXIT " << nonterm_name(static_cast<N>(event.id)); break;
    case E::Token:
      text_ << "TOKEN " << (event.token ? token_kind_name(event.token->kind) : "?") << ' ';
      if (event.token && event.token->kind == K::Ident)
        print_name(text_, event.token->lexeme);
      else if (event.token && event.token->kind == K::Integer)
        text_ << event.token->value;
      else
        text_ << '-';
      text_ << ' ';
      print_range(text_, event.token ? event.token->range : event.range);
      break;
    case E::Action:
      text_ << "ACTION ";
      print_action(text_, static_cast<A>(event.id));
      text_ << ' ';
      print_pos(text_, event.range.begin);
      break;
    case E::Error:
      text_ << "ERROR ";
      if (event.id != 0)
        text_ << event.id;
      else
        text_ << '-';
      text_ << ' ';
      print_range(text_, event.range);
      break;
    default: text_ << "UNKNOWN " << static_cast<unsigned>(event.kind); break;
  }
  text_ << '\n';
  if (next_) next_->on_event(event);
}

void TeeEventSink::on_event(const Event& event) {
  first_.on_event(event);
  second_.on_event(event);
}

// 契约 §2、§4：构造独立词法参考序列，使用同一套严格模式 Lexer。
// 只借用源码到构造完成。词法错误由实际编译链报告，参考序列用于比较成功扫描的词。
EventValidator::EventValidator(std::string_view source, EventValidationOptions options)
    : options_(options), source_size_(source.size()) {
  NameTable names;
  IgnoreLexDiagnostics diagnostics;
  Lexer lexer(source, names, diagnostics, options.file);
  do {
    reference_.push_back(lexer.next());
  } while (reference_.back().kind != K::Eof);
}

void EventValidator::reject(SourceRange range, std::string message) {
  violations_.push_back({sequence_, range, std::move(message)});
}

// 契约 §4：检查区间、根和事件角色后分派。恢复标记只放宽受影响产生式的缺项。
void EventValidator::on_event(const Event& event) {
  if (finished_) {
    reject(event.range, "finish 后收到额外事件");
    ++sequence_;
    return;
  }
  last_range_ = event.range;
  const auto [file, begin, finish_pos] = event.range;
  if (begin.line == 0 || begin.col == 0 || finish_pos.line == 0 || finish_pos.col == 0 ||
      begin.offset > finish_pos.offset || (source_size_ && finish_pos.offset > *source_size_)) {
    reject(event.range, "事件区间倒序、越界或行列从 0 起");
  }
  if (source_size_ && file != options_.file) reject(event.range, "事件文件编号与源码不一致");
  if ((event.kind == E::Enter || event.kind == E::Exit || event.kind == E::Action) &&
      !equal_pos(begin, finish_pos)) {
    reject(event.range, "Enter/Exit/Action 必须为零宽锚点");
  }
  if (event.kind != E::Token && event.token) reject(event.range, "非 Token 事件携带单词指针");
  if (stack_.empty() && event.kind != E::Enter) reject(event.range, "根 Prog 外部的孤立事件");

  switch (event.kind) {
    case E::Enter: start(event); break;
    case E::Exit: end(event); break;
    case E::Token: token(event); break;
    case E::Action: action(event); break;
    case E::Error:
      if (event.id < 2000 || event.id >= 3000) reject(event.range, "Error 事件需要 2xxx 诊断编号");
      saw_error_ = true;
      for (auto& frame : stack_) frame.recovered = true;
      break;
    default: reject(event.range, "未知事件种类"); break;
  }
  ++sequence_;
}

// grammar/pl0.grammar：用子规则 Enter 消费父右部，再为新规则收集可选的右部。
void EventValidator::start(const Event& event) {
  if (event.id == 0 || event.id >= static_cast<std::uint16_t>(N::Count_)) {
    reject(event.range, "Enter 非终结符编号非法");
    return;
  }
  const auto rule_id = static_cast<N>(event.id);
  if (stack_.empty()) {
    if (rule_id != N::Prog || sequence_ != 0) reject(event.range, "唯一根产生式必须为 Prog");
  } else {
    consume(n(rule_id), event.range);
  }
  if (last_token_ && last_token_->file == event.range.file &&
      event.range.begin.offset < last_token_->end.offset) {
    reject(event.range, "Enter 锚点早于上一个单词末尾");
  }
  if (source_size_ && !saw_error_ && reference_cursor_ < reference_.size() &&
      !equal_pos(event.range.begin, reference_[reference_cursor_].range.begin)) {
    reject(event.range, "Enter 锚点与当前超前词起点不一致");
  }
  Frame frame{rule_id, event.range, tokens_seen_};
  const auto first = std::ranges::lower_bound(kProductions, rule_id, {}, &EventProduction::lhs);
  for (auto it = first; it != std::end(kProductions) && it->lhs == rule_id; ++it) {
    frame.candidates.push_back({it, 0});
  }
  stack_.push_back(std::move(frame));
}

void EventValidator::end(const Event& event) {
  if (event.id == 0 || event.id >= static_cast<std::uint16_t>(N::Count_)) {
    reject(event.range, "Exit 非终结符编号非法");
    return;
  }
  if (stack_.empty()) return;
  const auto& frame = stack_.back();
  if (static_cast<N>(event.id) != frame.rule) {
    reject(event.range, "Exit 与栈顶不匹配，期望 " + std::string{nonterm_name(frame.rule)});
    return;
  }
  if (!frame.recovered && !frame.candidates.empty() &&
      std::ranges::none_of(frame.candidates, [](const Candidate& candidate) {
        return candidate.next == candidate.production->size;
      })) {
    reject(event.range, "Exit 前产生式尚有缺项：" + std::string{nonterm_name(frame.rule)});
  }
  const auto anchor = tokens_seen_ == frame.tokens_before ? frame.entry.begin : last_token_->end;
  if (!equal_pos(event.range.begin, anchor)) {
    reject(event.range, "Exit 锚点必须是本规则末词终点或空规则进入点");
  }
  if (stack_.size() == 1 && frame.rule == N::Prog) ++approved_roots_;
  stack_.pop_back();
}

// grammar/pl0.grammar：只推进已发事件对应的候选右部，错误恢复时可跳过缺项。
// 即使跳过缺项，已匹配的右部位置也不可后退，仍会发现重复和倒序。
void EventValidator::consume(EventSlot slot, SourceRange range) {
  if (stack_.empty()) return;
  auto& frame = stack_.back();
  if (frame.candidates.empty()) return;
  auto kept = frame.candidates.begin();
  for (auto candidate : frame.candidates) {
    const auto rhs = candidate.production->slots();
    if (frame.recovered) {
      while (candidate.next < rhs.size() && rhs[candidate.next] != slot) ++candidate.next;
    }
    if (candidate.next == rhs.size() || rhs[candidate.next] != slot) continue;
    ++candidate.next;
    *kept++ = candidate;
  }
  frame.candidates.erase(kept, frame.candidates.end());
  if (frame.candidates.empty()) {
    reject(range, "事件不符合 " + std::string{nonterm_name(frame.rule)} +
                      " 的文法右部，存在缺项、重复或顺序错误");
  }
}

void EventValidator::action(const Event& event) {
  const auto host = action_host(static_cast<A>(event.id));
  if (host == N{}) {
    reject(event.range, "Action 语义动作编号非法");
    return;
  }
  if (!stack_.empty() && stack_.back().rule != host) {
    reject(event.range, "动作直接宿主应为 " + std::string{nonterm_name(host)});
    return;
  }
  if (!last_token_ || !equal_pos(event.range.begin, last_token_->end)) {
    reject(event.range, "Action 锚点必须是上一真实单词的终点");
  }
  consume(a(static_cast<A>(event.id)), event.range);
}

void EventValidator::token(const Event& event) {
  if (event.id != 0) reject(event.range, "Token 事件编号必须为 0");
  if (!event.token) {
    reject(event.range, "Token 事件缺少单词指针");
    return;
  }
  const auto& actual = *event.token;
  if (static_cast<unsigned>(actual.kind) >= static_cast<unsigned>(K::Count_)) {
    reject(event.range, "单词种别码非法");
    return;
  }
  if (!equal_range(actual.range, event.range))
    reject(event.range, "Token 事件区间与单词区间不一致");
  if (saw_eof_) reject(event.range, "EOF 之后出现额外 Token");
  if (actual.kind == K::Eof) {
    saw_eof_ = true;
    if (!equal_pos(event.range.begin, event.range.end)) reject(event.range, "EOF 区间必须为零宽");
  }
  if (last_token_ && last_token_->file == actual.range.file &&
      actual.range.begin.offset < last_token_->end.offset) {
    reject(event.range, "Token 区间重叠或向前倒退");
  }
  last_token_ = actual.range;
  ++tokens_seen_;
  if (source_size_) compare_token(actual, event.range);
  consume(t(actual.kind), event.range);
}

// 契约 §2、§4：比较词法种别、原文、数值与完整区间。名字表编号跨实例可不同。
void EventValidator::compare_token(const Token& actual, SourceRange event_range) {
  if (saw_error_ && options_.allow_skipped_tokens_after_error) {
    while (reference_cursor_ < reference_.size() &&
           reference_[reference_cursor_].range.begin.offset < actual.range.begin.offset) {
      ++reference_cursor_;
    }
  }
  if (reference_cursor_ == reference_.size()) {
    reject(event_range, "Token 数量超过源码词法序列");
    return;
  }
  const auto& expected = reference_[reference_cursor_++];
  if (actual.kind != expected.kind) reject(event_range, "Token 种别与源码不一致");
  if (actual.lexeme != expected.lexeme) reject(event_range, "Token 原文或标识符名字与源码不一致");
  if (expected.kind != K::Ident && actual.value != expected.value) {
    reject(event_range, "Token 属性值与源码不一致");
  }
  if (!equal_range(actual.range, expected.range)) reject(event_range, "Token 字节区间与源码不一致");
}

const std::vector<EventViolation>& EventValidator::finish() {
  if (finished_) return violations_;
  finished_ = true;
  if (sequence_ == 0) reject(last_range_, "事件流为空");
  if (!stack_.empty()) reject(stack_.back().entry, "事件流结束时仍有未闭合的 Enter");
  if (approved_roots_ != 1) reject(last_range_, "事件流必须恰好完成一次根 Prog");
  if (source_size_ && reference_cursor_ < reference_.size() &&
      !(saw_error_ && options_.allow_skipped_tokens_after_error)) {
    reject(reference_[reference_cursor_].range, "Token 数量少于源码词法序列");
  }
  return violations_;
}

}  // namespace pl0::explain
