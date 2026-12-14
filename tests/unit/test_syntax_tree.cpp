#include <algorithm>
#include <array>
#include <stdexcept>

#include "../../src/explain/syntax_tree.hpp"
#include "../../src/pipeline/dump_json.hpp"
#include "check.hpp"

namespace p5_test {
pl0::pipeline::CompileResult compile_fixture(std::string_view name, pl0::Profile profile);
std::string read_fixture(std::string_view name, std::string_view file);
}

namespace {

using namespace pl0;
using namespace pl0::explain;
using namespace pl0::pipeline;
using namespace std::string_view_literals;

bool covers(SourceRange outer, SourceRange inner) {
  return outer.file == inner.file && outer.begin.offset <= inner.begin.offset &&
         inner.end.offset <= outer.end.offset;
}

void check_tree(const ParseTree& tree, const std::vector<Token>& tokens) {
  CHECK(!tree.empty());
  std::size_t next_token = 0;
  for (std::size_t i = 0; i < tree.size(); ++i) {
    const auto& node = tree[i];
    CHECK_EQ(node.id, i);
    if (node.kind == ParseKind::Token) {
      CHECK(node.children.empty());
      const auto index = node.token.value_or(tokens.size());
      CHECK_EQ(index, next_token++);
      const auto& token = tokens.at(index);
      CHECK(node.token_kind == token.kind);
      CHECK_EQ(node.lexeme, token.lexeme);
      CHECK(covers(node.range, token.range) && covers(token.range, node.range));
    } else if (node.kind == ParseKind::Rule) {
      std::vector<EventSlot> slots;
      for (const auto id : node.children) {
        const auto& child = tree.at(id);
        CHECK(child.parent == i);
        CHECK(id > i);
        if (child.range.begin.offset != child.range.end.offset) CHECK(covers(node.range, child.range));
        if (child.kind == ParseKind::Rule)
          slots.push_back({EventKind::Enter, static_cast<std::uint16_t>(child.rule)});
        else if (child.kind == ParseKind::Token)
          slots.push_back({EventKind::Token, static_cast<std::uint16_t>(child.token_kind)});
        else
          slots.push_back({EventKind::Action, static_cast<std::uint16_t>(child.action)});
      }
      CHECK(std::ranges::any_of(event_productions(), [&](const EventProduction& prod) {
        return prod.lhs == node.rule && std::ranges::equal(prod.slots(), slots);
      }));
    } else {
      CHECK(node.children.empty());
    }
  }
  CHECK_EQ(next_token, tokens.size());
}

std::vector<NameBinding> bindings_for(const CompileResult& result) {
  // 从两个独立归档建立手算绑定索引。每个 Name 必须只有一个位置匹配。
  std::vector<NameBinding> bindings;
  for (const auto& symbol : result.symbols) bindings.push_back({symbol.decl, symbol.id});
  for (const auto& entry : result.xref) {
    for (const auto& ref : entry.references) bindings.push_back({ref.range, entry.symbol});
  }
  return bindings;
}

bool is_statement(AstKind kind, QOp op) {
  switch (op) {
    case QOp::Read: return kind == AstKind::Read;
    case QOp::Write: return kind == AstKind::Write;
    case QOp::Assign: return kind == AstKind::Assign;
    case QOp::Param:
    case QOp::Call: return kind == AstKind::Call;
    case QOp::Odd:
    case QOp::Jmp:
    case QOp::JEq:
    case QOp::JNe:
    case QOp::JLt:
    case QOp::JLe:
    case QOp::JGt:
    case QOp::JGe:
    case QOp::Jz: return kind == AstKind::If || kind == AstKind::While;
    default: return kind >= AstKind::Assign && kind <= AstKind::Write;
  }
}

void check_ast(const CompileResult& result, const Ast& ast) {
  const auto bindings = bindings_for(result);
  for (const auto& node : ast) {
    if (node.kind == AstKind::Name) {
      std::size_t matches = 0;
      for (const auto& binding : bindings) {
        if (covers(binding.range, node.range) && covers(node.range, binding.range)) {
          CHECK(node.sym == binding.sym);
          ++matches;
        }
      }
      CHECK_EQ(matches, std::size_t{1});
    }
    for (const auto child : node.children) CHECK(ast.at(child).parent == node.id);
  }
  for (const auto& fn : result.module->functions) {
    std::vector<std::string_view> expected;
    for (const auto& quad : fn.code) {
      if (quad.op == QOp::Enter || quad.op == QOp::Ret) continue;
      const auto& range = result.sources.at(quad.prov);
      CHECK(std::ranges::any_of(ast, [&](const AstNode& node) {
        return is_statement(node.kind, quad.op) && covers(node.range, range);
      }));
      constexpr std::string_view names[]{"+", "-", "*", "/", "mod", "neg", "odd"};
      if (quad.op >= QOp::Add && quad.op <= QOp::Odd) {
        expected.push_back(names[static_cast<std::size_t>(quad.op)]);
        CHECK(std::ranges::any_of(ast, [&](const AstNode& node) {
          return (node.kind == AstKind::Binary || node.kind == AstKind::Neg || node.kind == AstKind::Odd) &&
                 covers(node.range, range);
        }));
      }
    }
    const auto scope = std::ranges::find_if(ast, [&](const AstNode& node) {
      return (node.kind == AstKind::Program || node.kind == AstKind::Proc) &&
             ast.at(node.children.at(0)).sym == fn.proc;
    });
    CHECK(scope != ast.end());
    if (scope == ast.end()) continue;
    std::vector<std::string_view> actual;
    const auto postorder = [&](auto&& self, const AstNode& node) -> void {
      if (node.kind == AstKind::Proc) return;
      for (auto child : node.children) self(self, ast.at(child));
      if (node.kind == AstKind::Binary) actual.push_back(node.text);
      if (node.kind == AstKind::Neg) actual.push_back("neg");
      if (node.kind == AstKind::Odd) actual.push_back("odd");
    };
    postorder(postorder, ast.at(scope->children.back()));
    CHECK(actual == expected);
  }
}

TEST_CASE("分析树与 AST：产生式、真实单词、范围、绑定和手写基准") {
  for (const auto name : {"arithmetic"sv, "branch_loop"sv, "fact_recursive"sv, "m3/textbook_s23"sv, "m3/call_args"sv}) {
    const auto result = p5_test::compile_fixture(name, Profile::Basic);
    if (!result.module) continue;
    const auto tree = build_parse_tree(result.recorded_events, result.tokens);
    check_tree(tree, result.tokens);
    const auto ast = build_ast(tree, bindings_for(result));
    CHECK(!ast.empty());
    check_ast(result, ast);
    if (name == "m3/textbook_s23") {
      const auto plus = std::find_if(ast.rbegin(), ast.rend(), [](const AstNode& node) {
        return node.kind == AstKind::Binary && node.text == "+";
      });
      CHECK(plus != ast.rend());
      if (plus != ast.rend()) {
        const auto& left = ast.at(plus->children.at(0));
        CHECK(left.kind == AstKind::Binary && left.text == "+");
        CHECK(ast.at(plus->children.at(1)).text == "/");
      }
    }
    if (name == "arithmetic" || name == "branch_loop") {
      const auto document = p5_test::read_fixture(name, "expected-ast.md");
      const auto first = document.find("\x60\x60\x60text\n") + 8;
      const auto last = document.find("\x60\x60\x60", first);
      CHECK_EQ(ast_text(ast), document.substr(first, last - first));
    }
    CHECK(parse_tree_dot(tree).starts_with("digraph {\n"));
    CHECK(parse_tree_dot(tree).find("n0 -> n1") != std::string::npos);
    CHECK(ast_dot(ast).find(" -> ") != std::string::npos);
  }
}

TEST_CASE("分析树：错误事件与不匹配的词法下标，DOT 标签正确转义") {
  auto result = p5_test::compile_fixture("arithmetic", Profile::Basic);
  const auto it = std::ranges::find_if(result.recorded_events, [](const RecordedEvent& event) {
    return event.kind == EventKind::Token;
  });
  CHECK(it != result.recorded_events.end());
  if (it == result.recorded_events.end()) return;
  it->token = result.tokens.size();
  CHECK(build_parse_tree(result.recorded_events, result.tokens).empty());
  it->kind = EventKind::Error;
  CHECK(build_parse_tree(result.recorded_events, result.tokens).empty());

  std::ostringstream label;
  write_dot_label(label, "\"a\\b\n\t");
  CHECK_EQ(label.str(), "\"\\\"a\\\\b\\n\\t\"");
  for (const auto view : {"parse_tree"sv, "ast"sv}) {
    try {
      dump_json(CompileResult{}, std::array{view});
      CHECK(false);
    } catch (const std::invalid_argument& error) {
      CHECK(std::string_view(error.what()).find("record_events") != std::string_view::npos);
    }
  }
}

}  // namespace
