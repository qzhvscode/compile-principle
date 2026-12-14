#include "syntax_tree.hpp"

#include <map>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "json_text.hpp"

namespace pl0::explain {
namespace {

using K = TokenKind;
using A = AstKind;

SourceRange cover(SourceRange left, SourceRange right) {
  return {left.file, left.begin, right.end};
}

auto range_key(const SourceRange& range) {
  return std::tuple{range.file, range.begin.offset, range.end.offset,
                    range.begin.line, range.begin.col, range.end.line, range.end.col};
}

std::string_view ast_name(A kind) {
  constexpr std::string_view names[]{
      "Program", "Proc", "Const", "Var", "Param", "Block", "Compound", "Assign", "If", "While",
      "Call", "Read", "Write", "Binary", "Neg", "Odd", "Compare", "Name", "Number"};
  return names[static_cast<std::size_t>(kind)];
}

std::string ast_label(const AstNode& node) {
  std::string label(ast_name(node.kind));
  if (!node.text.empty()) label += " " + node.text;
  if (node.sym) label += " [s" + std::to_string(*node.sym) + "]";
  return label;
}

class AstBuilder {
 public:
  AstBuilder(const ParseTree& tree, std::span<const NameBinding> bindings) : tree_(tree) {
    for (const auto& binding : bindings) names_.try_emplace(range_key(binding.range), binding.sym);
  }

  Ast build() {
    const auto& root = tree_.front();
    const auto program = leaf(child(root, 1), A::Name);
    const auto body = block(child(root, 4));
    add(A::Program, root.range, {program, body});
    return std::move(ast_);
  }

 private:
  const ParseNode& child(const ParseNode& node, std::size_t index) const {
    return tree_.at(node.children.at(index));
  }

  SyntaxId add(A kind, SourceRange range, std::vector<SyntaxId> children = {},
               std::string text = {}, std::optional<SymId> sym = {}) {
    const auto id = ast_.size();
    for (auto node : children) ast_[node].parent = id;
    ast_.push_back({id, kind, range, {}, std::move(children), std::move(text), sym});
    return id;
  }

  SyntaxId leaf(const ParseNode& token, A kind) {
    std::optional<SymId> sym;
    if (kind == A::Name) {
      if (const auto it = names_.find(range_key(token.range)); it != names_.end()) sym = it->second;
    }
    return add(kind, token.range, {}, token.lexeme, sym);
  }

  template <typename Convert>
  void list(std::vector<SyntaxId>& children, const ParseNode& head, Convert convert,
            std::size_t first = 0, std::size_t tail = 1) {
    if (head.children.empty()) return;
    children.push_back(convert(child(head, first)));
    for (auto* next = &child(head, tail); !next->children.empty(); next = &child(*next, 2)) {
      children.push_back(convert(child(*next, 1)));
    }
  }

  SyntaxId declaration(const ParseNode& node, A kind) {
    std::vector<SyntaxId> children{leaf(child(node, 0), A::Name)};
    if (kind == A::Const) children.push_back(leaf(child(node, 2), A::Number));
    return add(kind, node.range, std::move(children));
  }

  SyntaxId proc(const ParseNode& node) {
    std::vector<SyntaxId> children{leaf(child(node, 1), A::Name)};
    list(children, child(node, 4), [&](const ParseNode& item) { return declaration(item, A::Param); });
    children.push_back(block(child(node, 7)));
    return add(A::Proc, node.range, std::move(children));
  }

  SyntaxId block(const ParseNode& node) {
    std::vector<SyntaxId> children;
    list(children, child(node, 0), [&](const ParseNode& item) { return declaration(item, A::Const); }, 1, 2);
    list(children, child(node, 1), [&](const ParseNode& item) { return declaration(item, A::Var); }, 1, 2);
    list(children, child(node, 2), [&](const ParseNode& item) { return proc(item); });
    children.push_back(compound(child(node, 4)));
    return add(A::Block, node.range, std::move(children));
  }

  SyntaxId compound(const ParseNode& node) {
    std::vector<SyntaxId> children;
    list(children, node, [&](const ParseNode& item) { return statement(item); }, 1, 2);
    return add(A::Compound, node.range, std::move(children));
  }

  SyntaxId statement(const ParseNode& node) {
    const auto& first = child(node, 0);
    if (first.kind == ParseKind::Rule) return compound(first);
    std::vector<SyntaxId> children;
    A kind;
    switch (first.token_kind) {
      case K::Ident:
        kind = A::Assign;
        children.push_back(leaf(first, A::Name));
        children.push_back(exp(child(node, 2)));
        break;
      case K::KwIf: {
        kind = A::If;
        children.push_back(condition(child(node, 1)));
        children.push_back(statement(child(node, 4)));
        const auto& otherwise = child(node, 5);
        if (!otherwise.children.empty()) children.push_back(statement(child(otherwise, 2)));
        break;
      }
      case K::KwWhile:
        kind = A::While;
        children.push_back(condition(child(node, 2)));
        children.push_back(statement(child(node, 5)));
        break;
      case K::KwCall:
        kind = A::Call;
        children.push_back(leaf(child(node, 1), A::Name));
        list(children, child(node, 2), [&](const ParseNode& item) { return exp(child(item, 0)); }, 1, 2);
        break;
      case K::KwRead:
        kind = A::Read;
        list(children, node, [&](const ParseNode& item) { return leaf(child(item, 0), A::Name); }, 2, 3);
        break;
      case K::KwWrite:
        kind = A::Write;
        list(children, node, [&](const ParseNode& item) { return exp(child(item, 0)); }, 2, 3);
        break;
      default: throw std::logic_error("分析树含未知语句");
    }
    return add(kind, node.range, std::move(children));
  }

  SyntaxId condition(const ParseNode& node) {
    const auto& first = child(node, 0);
    if (first.kind == ParseKind::Token) {
      const auto value = exp(child(node, 1));
      return add(A::Odd, node.range, {value});
    }
    const auto left = exp(first);
    const auto right = exp(child(node, 2));
    return add(A::Compare, node.range, {left, right}, child(child(node, 1), 0).lexeme);
  }

  template <typename Convert>
  SyntaxId fold(SyntaxId left, SourceRange start, const ParseNode& tail, Convert convert) {
    for (auto* next = &tail; !next->children.empty(); next = &child(*next, 3)) {
      const auto& operand = child(*next, 1);
      const auto right = convert(operand);
      left = add(A::Binary, cover(start, operand.range), {left, right},
                 child(child(*next, 0), 0).lexeme);
    }
    return left;
  }

  SyntaxId exp(const ParseNode& node) {
    const auto& sign = child(node, 0);
    const auto& lhs = child(node, 1);
    auto left = term(lhs);
    if (!sign.children.empty() && child(sign, 0).token_kind == K::Minus) {
      left = add(A::Neg, cover(sign.range, lhs.range), {left});
    }
    return fold(left, node.range, child(node, 3), [&](const ParseNode& item) { return term(item); });
  }

  SyntaxId term(const ParseNode& node) {
    const auto left = factor(child(node, 0));
    return fold(left, node.range, child(node, 1), [&](const ParseNode& item) { return factor(item); });
  }

  SyntaxId factor(const ParseNode& node) {
    const auto& first = child(node, 0);
    if (first.token_kind == K::Ident) return leaf(first, A::Name);
    if (first.token_kind == K::Integer) return leaf(first, A::Number);
    return exp(child(node, 1));
  }

  const ParseTree& tree_;
  Ast ast_;
  std::map<decltype(range_key(SourceRange{})), SymId> names_;
};

template <typename Node>
void common_json(std::ostream& out, const Node& node) {
  out << "{\"id\":" << node.id << ",\"parent\":";
  json_text::write_nullable(out, node.parent);
  out << ",\"children\":[";
  for (std::size_t i = 0; i < node.children.size(); ++i) {
    if (i != 0) out << ',';
    out << node.children[i];
  }
  out << "],\"range\":";
  json_text::write_range(out, node.range);
}

void nullable_string(std::ostream& out, bool present, std::string_view value) {
  if (present)
    json_text::write_string(out, value);
  else
    out << "null";
}

template <typename Tree, typename Label>
std::string dot(const Tree& tree, Label label) {
  auto out = json_text::stream();
  out << "digraph {\n";
  for (const auto& node : tree) {
    out << "  n" << node.id << " [label=";
    write_dot_label(out, label(node));
    out << "];\n";
    for (const auto child : node.children) out << "  n" << node.id << " -> n" << child << ";\n";
  }
  out << "}\n";
  return out.str();
}

void write_ast_text(std::ostream& out, const Ast& ast, SyntaxId id, std::size_t depth) {
  const auto& node = ast.at(id);
  out << std::string(depth * 2, ' ') << ast_label(node) << '\n';
  for (const auto child : node.children) write_ast_text(out, ast, child, depth + 1);
}

}  // namespace

ParseTree build_parse_tree(std::span<const RecordedEvent> events, std::span<const Token> tokens) {
  EventValidator validator;
  ParseTree result;
  std::vector<SyntaxId> parents;
  for (const auto& item : events) {
    if (item.kind == EventKind::Error) return {};
    const Token* token = nullptr;
    if (item.kind == EventKind::Token) {
      if (!item.token || *item.token >= tokens.size()) return {};
      token = &tokens[*item.token];
    }
    validator.on_event({item.kind, item.id, token, item.range, item.prov});
    if (!validator.violations().empty()) return {};
    if (item.kind == EventKind::Exit) {
      result[parents.back()].range.end = item.range.end;
      parents.pop_back();
      continue;
    }
    const auto id = result.size();
    const auto parent = parents.empty() ? std::nullopt : std::optional{parents.back()};
    ParseNode node{id, ParseKind::Rule, item.range, parent, {}, {}, {}, {}, {}, {}};
    if (item.kind == EventKind::Enter) {
      node.rule = static_cast<NontermId>(item.id);
      parents.push_back(id);
    } else if (token) {
      node.kind = ParseKind::Token;
      node.token_kind = token->kind;
      node.token = item.token;
      node.lexeme = token->lexeme;
    } else {
      node.kind = ParseKind::Marker;
      node.action = static_cast<ActionId>(item.id);
    }
    if (parent) result[*parent].children.push_back(id);
    result.push_back(std::move(node));
  }
  if (!validator.finish().empty()) return {};
  return result;
}

Ast build_ast(const ParseTree& tree, std::span<const NameBinding> bindings) {
  return tree.empty() ? Ast{} : AstBuilder(tree, bindings).build();
}

std::string parse_label(const ParseNode& node) {
  if (node.kind == ParseKind::Rule) return std::string(nonterm_name(node.rule));
  if (node.kind == ParseKind::Marker) return std::string(action_name(node.action));
  return node.lexeme.empty() ? std::string(token_kind_name(node.token_kind)) : node.lexeme;
}

void write_dot_label(std::ostream& out, std::string_view label) {
  out.put('"');
  for (char ch : label) {
    switch (ch) {
      case '\\':
      case '"': out.put('\\').put(ch); break;
      case '\n': out << "\\n"; break;
      case '\r': out << "\\r"; break;
      case '\t': out << "\\t"; break;
      default:
        if (static_cast<unsigned char>(ch) < 0x20)
          out << "\\\\x" << "0123456789abcdef"[static_cast<unsigned char>(ch) >> 4]
              << "0123456789abcdef"[static_cast<unsigned char>(ch) & 0xf];
        else
          out.put(ch);
        break;
    }
  }
  out.put('"');
}

std::string parse_tree_json(const ParseTree& tree) {
  auto out = json_text::stream();
  out << '[';
  for (const auto& node : tree) {
    if (node.id != 0) out << ',';
    common_json(out, node);
    const bool rule = node.kind == ParseKind::Rule;
    const bool token = node.kind == ParseKind::Token;
    out << ",\"kind\":\"" << (rule ? "Rule" : token ? "Token" : "Marker") << "\",\"rule\":";
    nullable_string(out, rule, nonterm_name(node.rule));
    out << ",\"token_kind\":";
    nullable_string(out, token, token_kind_name(node.token_kind));
    out << ",\"action\":";
    nullable_string(out, !rule && !token, action_name(node.action));
    out << ",\"token\":";
    json_text::write_nullable(out, node.token);
    out << ",\"lexeme\":";
    nullable_string(out, token, node.lexeme);
    out << '}';
  }
  out << ']';
  return out.str();
}

std::string ast_json(const Ast& ast) {
  auto out = json_text::stream();
  out << '[';
  for (const auto& node : ast) {
    if (node.id != 0) out << ',';
    common_json(out, node);
    out << ",\"kind\":\"" << ast_name(node.kind) << "\",\"text\":";
    nullable_string(out, !node.text.empty(), node.text);
    out << ",\"sym\":";
    json_text::write_nullable(out, node.sym);
    out << '}';
  }
  out << ']';
  return out.str();
}

std::string parse_tree_dot(const ParseTree& tree, std::span<const std::string> annotations) {
  if (!annotations.empty() && annotations.size() != tree.size()) {
    throw std::invalid_argument("分析树注释数量与节点数不同");
  }
  return dot(tree, [&](const ParseNode& node) {
    auto label = parse_label(node);
    if (!annotations.empty() && !annotations[node.id].empty()) label += "\n" + annotations[node.id];
    return label;
  });
}

std::string ast_dot(const Ast& ast) { return dot(ast, ast_label); }

std::string ast_text(const Ast& ast) {
  auto out = json_text::stream();
  if (!ast.empty()) write_ast_text(out, ast, ast.back().id, 0);
  return out.str();
}

}  // namespace pl0::explain
