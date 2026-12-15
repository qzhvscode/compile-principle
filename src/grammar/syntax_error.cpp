#include "syntax_error.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace pl0::grammar {
namespace {

using K = TokenKind;
using N = NontermId;

DiagCode expected_token_code(TokenKind kind) noexcept {
  using namespace diag_code;
  switch (kind) {
    case TokenKind::Ident: return kExpectedIdentifier;
    case TokenKind::Integer: return kExpectedInteger;
    case TokenKind::Semicolon: return kExpectedSemicolon;
    case TokenKind::RParen: return kExpectedRParen;
    case TokenKind::LParen: return kExpectedLParen;
    case TokenKind::KwThen: return kExpectedThen;
    case TokenKind::KwDo: return kExpectedDo;
    case TokenKind::KwEnd: return kExpectedEnd;
    case TokenKind::Assign: return kExpectedAssign;
    case TokenKind::Eof: return kTrailingToken;
    default: return kUnexpectedToken;
  }
}

std::string_view terminal_name(K kind) {
  switch (kind) {
    case K::Ident: return "标识符";
    case K::Integer: return "整数";
    case K::Eof: return "文件结束";
    default: return token_kind_name(kind);
  }
}

DiagCode role_code(std::optional<N> role) {
  switch (role.value_or(N::Prog)) {
    case N::Statement: return diag_code::kExpectedStatement;
    case N::Exp:
    case N::Term:
    case N::Factor: return diag_code::kExpectedExpression;
    case N::RelOp: return diag_code::kExpectedRelation;
    default: return diag_code::kUnexpectedToken;
  }
}

std::string display(DiagCode code, const std::vector<K>& terminals) {
  switch (code) {
    case diag_code::kExpectedStatement: return "语句";
    case diag_code::kExpectedExpression: return "表达式";
    case diag_code::kExpectedRelation: return "关系运算符";
    default: break;
  }
  std::string text;
  for (std::size_t i = 0; i < std::min<std::size_t>(4, terminals.size()); ++i) {
    if (i != 0) text += "、";
    text += terminal_name(terminals[i]);
  }
  if (terminals.size() > 4) text += "等";
  return text.empty() ? "其他单词" : text;
}

}  // namespace

const Grammar& strict_grammar() {
  static const Grammar grammar = [] {
    Grammar result;
    std::string error;
    if (!Grammar::load_text(embedded_pl0_grammar(), result, error)) {
      throw std::logic_error(error);
    }
    return result;
  }();
  return grammar;
}

SyntaxExpectation expect_terminal(K kind) {
  SyntaxExpectation expected;
  expected.terminals.insert(kind);
  return expected;
}

SyntaxExpectation expect_rule(const Grammar& grammar, N rule) {
  const auto id = static_cast<std::uint16_t>(rule);
  SyntaxExpectation expected{grammar.first(id), rule};
  if (grammar.nullable(id)) {
    for (K kind : grammar.follow(id).list()) expected.terminals.insert(kind);
  }
  return expected;
}

Diag syntax_diagnostic(const SyntaxExpectation& expected, const Token& actual) {
  auto terminals = expected.terminals.list();
  // 错误状态的候选集合可能包含被当前上下文排除的超前词。
  // 不将该词显示为期待项，也不能借此将原集合误判成单终结符期待。
  DiagCode code = role_code(expected.role);
  if (code == diag_code::kUnexpectedToken && terminals.size() == 1 && terminals.front() != actual.kind) {
    code = expected_token_code(terminals.front());
  }
  std::erase(terminals, actual.kind);
  Diag diag;
  diag.code = code;
  diag.range = actual.range;
  diag.message = "期待 " + display(code, terminals) + "，读到 " + std::string(terminal_name(actual.kind));
  return diag;
}

void SyntaxErrors::report(const SyntaxExpectation& expected, const Token& actual) {
  const auto& range = actual.range;
  const auto at_same_site = [&](const std::optional<SourceRange>& site) {
    return site && site->file == range.file && site->begin.offset == range.begin.offset;
  };
  if (at_same_site(last_)) return;
  last_ = range;
  auto diag = syntax_diagnostic(expected, actual);
  const auto code = diag.code;
  if (!at_same_site(announced_)) diags_.report(std::move(diag));
  events_.on_event({EventKind::Error, code, nullptr, range});
}

bool starts_statement(const Grammar& grammar, K kind) {
  return grammar.first(static_cast<std::uint16_t>(N::Statement)).contains(kind);
}

bool statement_sync(const Grammar& grammar, K kind) {
  return kind == K::Semicolon || kind == K::KwEnd || kind == K::Eof ||
         starts_statement(grammar, kind) ||
         grammar.follow(static_cast<std::uint16_t>(N::Statement)).contains(kind);
}

}  // namespace pl0::grammar
