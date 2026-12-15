#pragma once

#include <optional>

#include "grammar.hpp"

namespace pl0::grammar {

struct SyntaxExpectation {
  TerminalSet terminals;
  std::optional<NontermId> role;
};

SyntaxExpectation expect_terminal(TokenKind kind);
SyntaxExpectation expect_rule(const Grammar& grammar, NontermId rule);
const Grammar& strict_grammar();

/// 诊断与 Error 事件共用编号、范围。每个源位置至多报告一次语法错误。
class SyntaxErrors {
 public:
  SyntaxErrors(EventSink& events, DiagSink& diags) : events_(events), diags_(diags) {}

  void report(const SyntaxExpectation& expected, const Token& actual);

 private:
  EventSink& events_;
  DiagSink& diags_;
  std::optional<SourceRange> last_;
};

bool starts_statement(const Grammar& grammar, TokenKind kind);
bool statement_sync(const Grammar& grammar, TokenKind kind);

}  // namespace pl0::grammar
