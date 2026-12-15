#include "parser.hpp"

#include <optional>
#include <stdexcept>
#include <utility>

#include "../grammar/ll1.hpp"
#include "bnf_map.hpp"
#include "grammar.hpp"

namespace pl0::cminus {
namespace {
using K = TokenKind;
using N = CmNontermId;
using Kind = grammar::Symbol::Kind;

const grammar::LL1Table& predictions() {
  static const auto table = [] {
    grammar::LL1Table result;
    grammar::LL1Table::build(cminus_grammar(), result);
    return result;
  }();
  return table;
}

DiagCode terminal_code(K expected) {
  using namespace diag_code;
  switch (expected) {
    case K::Semicolon: return kExpectedSemicolon;
    case K::RParen: return kExpectedRParen;
    case K::LParen: return kExpectedLParen;
    case K::Ident: return kExpectedIdentifier;
    case K::Integer: return kExpectedInteger;
    case K::Eof: return kTrailingToken;
    default: return kUnexpectedToken;
  }
}

class Analyzer {
 public:
  Analyzer(CMinusLexer& lexer, EventSink& events, DiagSink& diagnostics,
           std::vector<Token>* scanned, BnfCoverage* coverage)
      : lexer_(lexer), events_(events), diagnostics_(diagnostics),
        scanned_(scanned), coverage_(coverage) {}

  void run() {
    if (scanned_) scanned_->clear();
    last_ = anchor(look().range);
    descend(grammar_.start());
  }

 private:
  static SourceRange anchor(SourceRange range) { return {range.file, range.begin, range.begin}; }

  const Token& look() {
    if (!next_) {
      next_ = lexer_.next();
      if (scanned_) scanned_->push_back(*next_);
    }
    return *next_;
  }

  void match() {
    const auto& token = look();
    events_.on_event({EventKind::Token, 0, &token, token.range, token.prov});
    last_ = {token.range.file, token.range.end, token.range.end};
    ++matched_;
    next_.reset();
  }

  void error(DiagCode code, std::string_view expected) {
    const auto& token = look();
    if (last_error_ == token.range.begin.offset) return;
    last_error_ = token.range.begin.offset;
    ++errors_;
    Diag diag;
    diag.code = code;
    diag.range = token.range;
    diag.message = "期待 " + std::string(expected) + "，读到 " +
                   std::string(cminus_token_name(token.kind));
    diagnostics_.report(std::move(diag));
    events_.on_event({EventKind::Error, code, nullptr, token.range});
  }

  void rule_error(std::uint16_t id) {
    switch (static_cast<N>(event_rule(id))) {
      case N::Statement:
        error(diag_code::kExpectedStatement, "语句");
        break;
      case N::Factor:
        error(diag_code::kExpectedExpression, "表达式");
        break;
      default: {
        std::string expected;
        for (K kind : grammar_.first(id).list()) {
          if (!expected.empty()) expected += "、";
          expected += cminus_token_name(kind);
        }
        error(diag_code::kUnexpectedToken, expected);
        break;
      }
    }
  }

  const grammar::Production* choose(std::uint16_t id) {
    const K next = look().kind;
    const auto& rules = grammar_.productions();
    const int chosen = predictions().entry(id, next);
    if (chosen >= 0) return &rules[static_cast<std::size_t>(chosen)];

    const auto rule = static_cast<N>(event_rule(id));
    const grammar::Production* first = nullptr;
    std::size_t alternatives = 0;
    for (const auto& candidate : rules) {
      if (candidate.lhs != id) continue;
      if (!first) first = &candidate;
      ++alternatives;
      if (grammar_.nullable_rhs(candidate)) {
        if (rule == N::StatementList && next != K::Eof && next != K::RBrace) return first;
        return &candidate;
      }
    }
    // 强制展开没有分支的规则，将错误定位到实际缺失的终结符。
    if (alternatives == 1 || rule == N::DeclTail || rule == N::VariableTail) return first;
    return nullptr;
  }

  void synchronize_statement() {
    const auto id = static_cast<std::uint16_t>(static_cast<std::uint16_t>(N::Statement) - 1000);
    while (look().kind != K::Eof && look().kind != K::RBrace && look().kind != K::Semicolon &&
           !grammar_.first(id).contains(look().kind)) {
      next_.reset();
    }
  }

  // 每次调用展开一个非终结符，按右部次序递归下降。
  // 预测表的首候选顺序使 else 绑定到最近的 if。
  bool descend(std::uint16_t id) {
    const auto start = anchor(look().range);
    const auto before = matched_;
    const auto rule = event_rule(id);
    events_.on_event({EventKind::Enter, rule, nullptr, start});

    const auto* production = choose(id);
    bool complete = false;
    if (production) {
      const auto errors_before = errors_;
      complete = expand(*production);
      if (complete && coverage_ && errors_ == errors_before) coverage_->record(production->index);
    } else {
      rule_error(id);
    }
    events_.on_event({EventKind::Exit, rule, nullptr, before == matched_ ? start : last_});
    return complete;
  }

  bool expand(const grammar::Production& production) {
    const auto rule = static_cast<N>(event_rule(production.lhs));
    for (const auto& symbol : production.rhs) {
      switch (symbol.kind) {
        case Kind::Terminal: {
          const auto expected = static_cast<K>(symbol.id);
          if (look().kind != expected) {
            error(terminal_code(expected), symbol.text);
            return false;
          }
          match();
          break;
        }
        case Kind::Nonterminal:
          if (!descend(symbol.id)) {
            if (rule != N::StatementList ||
                event_rule(symbol.id) != static_cast<std::uint16_t>(N::Statement)) return false;
            synchronize_statement();
          }
          break;
        case Kind::Action: {
          const auto action = cminus_action(symbol.text);
          if (!action) throw std::logic_error("未知 C− 动作 " + symbol.text);
          events_.on_event({EventKind::Action, static_cast<std::uint16_t>(*action), nullptr, last_});
          break;
        }
      }
    }
    return true;
  }

  CMinusLexer& lexer_;
  EventSink& events_;
  DiagSink& diagnostics_;
  std::vector<Token>* scanned_;
  BnfCoverage* coverage_;
  const grammar::Grammar& grammar_ = cminus_grammar();
  std::optional<Token> next_;
  std::optional<std::uint32_t> last_error_;
  SourceRange last_{};
  std::size_t matched_ = 0;
  std::size_t errors_ = 0;
};

}  // namespace

void CMinusParser::parse(CMinusLexer& lexer, EventSink& events, DiagSink& diagnostics) {
  Analyzer(lexer, events, diagnostics, scanned_, coverage_).run();
}

}  // namespace pl0::cminus
