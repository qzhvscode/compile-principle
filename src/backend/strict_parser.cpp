#include "strict_parser.hpp"

#include <array>
#include <bitset>
#include <optional>
#include <utility>

#include "../explain/event_tools.hpp"

namespace pl0::backend {
namespace {
using explain::EventProduction;
constexpr auto kKinds = static_cast<std::size_t>(TokenKind::Count_);
constexpr auto kRules = static_cast<std::size_t>(NontermId::Count_);
using First = std::bitset<kKinds + 1>;  // 最后一位表示可空
using FirstByRule = std::array<First, kRules>;

First first_of(const EventProduction& rule, const FirstByRule& first) {
  First starts;
  for (auto slot : rule.slots()) {
    if (slot.kind == EventKind::Token) return starts.set(slot.id);
    if (slot.kind == EventKind::Enter) {
      starts |= first[slot.id];
      if (!starts.test(kKinds)) return starts;
      starts.reset(kKinds);
    }
  }
  return starts.set(kKinds);
}

struct Predictions {
  std::array<std::array<const EventProduction*, kKinds>, kRules> table{};
  std::array<const EventProduction*, kRules> empty{};

  // 课件第 4 章预测分析。从公共产生式求 FIRST 集并建立入口表，动作不消耗单词。
  Predictions() {
    FirstByRule first{};
    FirstByRule previous;
    const auto rules = explain::event_productions();
    do {
      previous = first;
      for (const auto& rule : rules)
        first[static_cast<std::size_t>(rule.lhs)] |= first_of(rule, first);
    } while (previous != first);

    for (const auto& rule : rules) {
      const auto lhs = static_cast<std::size_t>(rule.lhs);
      const auto starts = first_of(rule, first);
      for (std::size_t i = 0; i < kKinds; ++i)
        if (starts.test(i)) table[lhs][i] = &rule;
      if (starts.test(kKinds)) empty[lhs] = &rule;
    }
  }

  const EventProduction* select(std::uint16_t lhs, TokenKind next) const {
    const auto* match = table[lhs][static_cast<std::size_t>(next)];
    return match ? match : empty[lhs];  // else 优先移入，归最近的 if。
  }
};

DiagCode expected_token(TokenKind kind) {
  using K = TokenKind;
  using namespace diag_code;
  switch (kind) {
    case K::Ident: return kExpectedIdentifier;
    case K::Integer: return kExpectedInteger;
    case K::Semicolon: return kExpectedSemicolon;
    case K::RParen: return kExpectedRParen;
    case K::LParen: return kExpectedLParen;
    case K::KwThen: return kExpectedThen;
    case K::KwDo: return kExpectedDo;
    case K::KwEnd: return kExpectedEnd;
    case K::Assign: return kExpectedAssign;
    case K::Eof: return kTrailingToken;
    default: return kUnexpectedToken;
  }
}

}  // namespace

void StrictParser::parse(TokenStream& stream, EventSink& sink, DiagSink& diags) {
  static const Predictions predictions;
  std::optional<Token> next;
  if (scanned_) scanned_->clear();
  auto look = [&]() -> const Token& {
    if (!next) {
      next = stream.next();
      if (scanned_) scanned_->push_back(*next);
    }
    return *next;
  };
  SourceRange last{};
  std::size_t consumed = 0;
  struct Frame {
    const EventProduction* rule;
    std::uint16_t id;
    SourceRange entry;
    std::size_t before;
    std::size_t cursor = 0;
  };
  std::vector<Frame> stack;
  bool failed = false;
  auto error = [&](DiagCode code, std::string_view expected) {
    const auto& token = look();
    Diag diag;
    diag.code = code;
    diag.range = token.range;
    diag.message =
        "期待 " + std::string(expected) + "，读到 " + std::string(token_kind_name(token.kind));
    diags.report(std::move(diag));
    sink.on_event({EventKind::Error, code, nullptr, token.range});
    failed = true;
  };
  auto enter = [&](std::uint16_t id) {
    const auto& token = look();
    const SourceRange anchor{token.range.file, token.range.begin, token.range.begin};
    sink.on_event({EventKind::Enter, id, nullptr, anchor});
    auto rule = predictions.select(id, token.kind);
    stack.push_back({rule, id, anchor, consumed});
    if (!rule) {
      const auto nt = static_cast<NontermId>(id);
      DiagCode code = diag_code::kUnexpectedToken;
      if (nt == NontermId::Statement) code = diag_code::kExpectedStatement;
      if (nt == NontermId::Exp || nt == NontermId::Term || nt == NontermId::Factor)
        code = diag_code::kExpectedExpression;
      if (nt == NontermId::RelOp) code = diag_code::kExpectedRelation;
      error(code, nonterm_name(nt));
    }
  };

  enter(static_cast<std::uint16_t>(NontermId::Prog));
  while (!stack.empty()) {
    auto& top = stack.back();
    if (failed || top.cursor == top.rule->size) {
      const auto anchor = consumed == top.before ? top.entry : last;
      sink.on_event({EventKind::Exit, top.id, nullptr, anchor});
      stack.pop_back();
      continue;
    }
    const auto slot = top.rule->rhs[top.cursor++];
    if (slot.kind == EventKind::Enter) {
      enter(slot.id);
    } else if (slot.kind == EventKind::Action) {
      sink.on_event({EventKind::Action, slot.id, nullptr, last});
    } else {
      const auto& token = look();
      const auto expected = static_cast<TokenKind>(slot.id);
      if (token.kind != expected) {
        error(expected_token(expected), token_kind_name(expected));
        continue;
      }
      sink.on_event({EventKind::Token, 0, &token, token.range, token.prov});
      last = {token.range.file, token.range.end, token.range.end};
      ++consumed;
      next.reset();
    }
  }
  // 即使语法分析提前结束，tokens 视图仍给出完整的词法序列（含一次 EOF）。
  if (scanned_ && failed)
    while (look().kind != TokenKind::Eof) next.reset();
}

}  // namespace pl0::backend
