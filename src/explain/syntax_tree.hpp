#pragma once

#include <optional>
#include <span>
#include <string>
#include <vector>

#include "event_tools.hpp"
#include "pl0/symbol.hpp"

namespace pl0::explain {

using SyntaxId = std::size_t;

enum class ParseKind { Rule, Token, Marker };

struct ParseNode {
  SyntaxId id;
  ParseKind kind;
  SourceRange range;
  std::optional<SyntaxId> parent;
  std::vector<SyntaxId> children;
  NontermId rule{};
  TokenKind token_kind{};
  ActionId action{};
  std::optional<std::size_t> token;
  std::string lexeme;
};

using ParseTree = std::vector<ParseNode>;

enum class AstKind {
  Program, Proc, Const, Var, Param, Block, Compound, Assign, If, While, Call, Read, Write,
  Binary, Neg, Odd, Compare, Name, Number
};

struct AstNode {
  SyntaxId id;
  AstKind kind;
  SourceRange range;
  std::optional<SyntaxId> parent;
  std::vector<SyntaxId> children;
  std::string text;
  std::optional<SymId> sym;
};

using Ast = std::vector<AstNode>;

struct NameBinding {
  SourceRange range;
  SymId sym;
};

/// 错误恢复或非规范事件流不构成严格文法的具体分析树。
ParseTree build_parse_tree(std::span<const RecordedEvent> events, std::span<const Token> tokens);
Ast build_ast(const ParseTree& tree, std::span<const NameBinding> bindings = {});
std::string parse_tree_json(const ParseTree& tree);
std::string parse_tree_dot(const ParseTree& tree, std::span<const std::string> annotations = {});
std::string ast_json(const Ast& ast);
std::string ast_text(const Ast& ast);
std::string ast_dot(const Ast& ast);

std::string parse_label(const ParseNode& node);
void write_dot_label(std::ostream& out, std::string_view label);

}  // namespace pl0::explain
