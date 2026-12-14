#include <algorithm>
#include <array>
#include <set>
#include <sstream>
#include <stdexcept>

#include "../../src/backend/module.hpp"
#include "../../src/pipeline/dump_json.hpp"
#include "../../src/vm/vm.hpp"
#include "check.hpp"

namespace p5_test {
pl0::pipeline::CompileResult compile_events(std::string_view source, std::string_view events,
                                            pl0::Profile profile);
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

std::string_view slice(std::string_view source, SourceRange range) {
  return source.substr(range.begin.offset, range.end.offset - range.begin.offset);
}

void check_graph(const CompileResult& result, const ParseTree& tree, const AttributeGraph& graph) {
  const auto attrs = graph.attributes();
  CHECK(!attrs.empty());
  for (std::size_t id = 0; id < attrs.size(); ++id) {
    const auto& attr = attrs[id];
    CHECK_EQ(attr.id, id);
    CHECK(attr.node < tree.size());
  }
  // 从具体分析树独立求后序，并与真实归约轨迹及综合属性登记序比对。
  std::vector<std::optional<std::size_t>> postorder(tree.size());
  std::size_t reduction = 0;
  const auto visit = [&](auto&& self, SyntaxId id) -> void {
    const auto& node = tree.at(id);
    if (node.kind != ParseKind::Rule) return;
    for (auto child : node.children) self(self, child);
    const auto& step = result.reductions.at(reduction);
    CHECK(step.rule == node.rule);
    CHECK_EQ(step.range.end.offset, node.range.end.offset);
    postorder[id] = reduction++;
  };
  visit(visit, 0);
  CHECK_EQ(reduction, result.reductions.size());
  std::optional<std::size_t> previous_reduction;
  for (const auto& attr : attrs) {
    if (attr.name != "place" || !postorder.at(attr.node)) continue;
    const auto index = *postorder[attr.node];
    CHECK(!previous_reduction || index > *previous_reduction);
    previous_reduction = index;
  }

  std::set<std::size_t> reflected;
  for (const auto& edge : graph.edges()) {
    CHECK(edge.from < edge.to && edge.to < attrs.size());
    CHECK(!edge.rule.empty());
    CHECK_EQ(edge.is_backpatch, edge.patch.has_value());
    if (!edge.patch || edge.to >= attrs.size()) continue;
    const auto& patch = *edge.patch;
    const auto& ledger = result.bottom_up_ledger.at(patch.seq);
    CHECK(reflected.insert(patch.seq).second);
    CHECK(ledger.op == ir::PatchOp::Backpatch);
    CHECK_EQ(patch.proc, ledger.proc);
    CHECK(ledger.target == patch.target);
    CHECK(ledger.sites == patch.sites);
    CHECK_EQ(attrs[edge.from].value, std::to_string(patch.target));
    CHECK(attrs[edge.to].name.starts_with("patched."));
    const auto& after = attrs[edge.to];
    const auto separator = after.value.find(" -> @");
    CHECK(separator != std::string::npos);
    CHECK(after.value.ends_with(" -> @" + std::to_string(patch.target)));
    CHECK(std::ranges::any_of(graph.edges(), [&](const AttrEdge& original) {
      return original.to == edge.to && !original.is_backpatch &&
             attrs[original.from].name == after.name.substr(8) &&
             attrs[original.from].value == after.value.substr(0, separator);
    }));
  }
  for (const auto& entry : result.bottom_up_ledger) {
    CHECK_EQ(reflected.contains(entry.seq), entry.op == ir::PatchOp::Backpatch);
  }

  // 每个实际声明读取其对应属性，逐层作用域核对槽位以及 +1 的依赖。
  std::size_t declarations = 0;
  for (const auto& attr : attrs) {
    const auto& node = tree.at(attr.node);
    if (attr.name != "offset") continue;
    for (const auto& edge : graph.edges()) {
      if (edge.to != attr.id) continue;
      const auto& previous = attrs[edge.from];
      CHECK_EQ(previous.name, "offset");
      const int advance = edge.rule.ends_with("+ 1") ? 1 : 0;
      CHECK_EQ(std::stoi(attr.value), std::stoi(previous.value) + advance);
    }
    if (node.rule != NontermId::VarItem && node.rule != NontermId::FormalItem) continue;
    ++declarations;
    const auto& token = tree.at(node.children.at(0));
    const auto it = std::ranges::find_if(result.symbols, [&](const Symbol& symbol) {
      return covers(symbol.decl, token.range) && covers(token.range, symbol.decl);
    });
    CHECK(it != result.symbols.end());
    if (it != result.symbols.end()) CHECK_EQ(attr.value, std::to_string(it->offset));
  }
  const auto expected = std::ranges::count_if(result.symbols, [](const Symbol& symbol) {
    return symbol.kind == SymKind::Var || symbol.kind == SymKind::Param;
  });
  CHECK_EQ(declarations, static_cast<std::size_t>(expected));

  // 每个表达式子树的临时量必须在该区间内由原 Module 发射；叶子值则与词法/符号绑定一致。
  for (const auto& attr : attrs) {
    const auto& node = tree.at(attr.node);
    if (attr.name != "place" || node.kind != ParseKind::Rule ||
        (node.rule != NontermId::Exp && node.rule != NontermId::Term &&
         node.rule != NontermId::Factor && node.rule != NontermId::Condition)) continue;
    CHECK(!attr.value.empty());
    if (attr.value.starts_with('t')) {
      const auto temp = std::stoll(attr.value.substr(1));
      CHECK(std::ranges::any_of(result.module->functions, [&](const Function& fn) {
        return std::ranges::any_of(fn.code, [&](const Quad& q) {
          return q.res.kind == Operand::Kind::Temp && q.res.value == temp &&
                 covers(node.range, result.sources.at(q.prov));
        });
      }));
    } else if (node.rule == NontermId::Factor) {
      const auto& token = tree.at(node.children.at(0));
      if (token.token_kind == TokenKind::Integer) {
        CHECK_EQ(attr.value, std::to_string(result.tokens.at(token.token.value()).value));
      } else if (token.token_kind == TokenKind::Ident) {
        bool bound = false;
        for (const auto& entry : result.xref) {
          for (const auto& ref : entry.references) {
            if (!covers(ref.range, token.range) || !covers(token.range, ref.range)) continue;
            const auto& symbol = result.symbols.at(entry.symbol);
            CHECK_EQ(attr.value, symbol.kind == SymKind::Const ? std::to_string(symbol.value)
                                                               : "s" + std::to_string(symbol.id));
            bound = true;
          }
        }
        CHECK(bound);
      }
    }
  }
}

std::string textbook_text(std::string_view source, const ParseTree& tree, const AttributeGraph& graph) {
  std::vector<bool> expression(tree.size());
  const auto mark = [&](auto&& self, SyntaxId id) -> void {
    expression[id] = true;
    for (const auto child : tree[id].children) self(self, child);
  };
  for (const auto& node : tree) {
    if (node.rule == NontermId::Exp && slice(source, node.range) == "3 * 5 + 4") mark(mark, node.id);
  }
  std::vector<std::string> labels(graph.attributes().size());
  std::ostringstream out;
  for (const auto& attr : graph.attributes()) {
    const auto& node = tree.at(attr.node);
    if (attr.name != "offset" && !(expression[node.id] && (attr.name == "inh" || attr.name == "place"))) {
      continue;
    }
    auto label = parse_label(node);
    if (node.kind == ParseKind::Rule) {
      const auto words = slice(source, node.range);
      label += "(" + std::string(words.empty() ? "ε"sv : words) + ")";
    }
    auto& row = labels[attr.id];
    row = label + "." + attr.name + " = " + attr.value;
    out << row << '\n';
  }
  out << '\n';
  for (const auto& edge : graph.edges()) {
    if (labels[edge.from].empty() || labels[edge.to].empty()) continue;
    out << labels[edge.from] << " -> " << labels[edge.to] << '\n';
  }
  return out.str();
}

TEST_CASE("属性图：课件 S19–S24 手写偏移、继承值和综合属性轨迹") {
  const auto source = p5_test::read_fixture("m6/textbook_attr", "prog.pl0");
  const auto events = p5_test::read_fixture("m6/textbook_attr", "expected-events.txt");
  const auto result = p5_test::compile_events(source, events, Profile::Advanced);
  CHECK(result.bottom_up_equal && result.module && result.violations.empty() && result.attribute_graph);
  if (!result.module || !result.attribute_graph) return;
  CHECK_EQ(result.events_text, events);
  const auto tree = build_parse_tree(result.recorded_events, result.tokens);
  const auto& graph = *result.attribute_graph;
  check_graph(result, tree, graph);

  const auto document = p5_test::read_fixture("m6/textbook_attr", "expected-annotated.md");
  const auto first = document.find("\x60\x60\x60text\n") + 8;
  const auto last = document.find("\x60\x60\x60", first);
  CHECK_EQ(textbook_text(source, tree, graph), document.substr(first, last - first));
  CHECK(annotated_tree_text(tree, graph).find(". inh = t0") != std::string::npos);
  CHECK(annotated_tree_dot(tree, graph).find("VarItem\\noffset = 3") != std::string::npos);
  CHECK(attribute_graph_text(graph).find("Exp.place := AddTail.place") != std::string::npos);

  const auto compiled = backend::compile_module(*result.module, {result.sources});
  std::istringstream input;
  backend::VM vm(compiled, input);
  for (unsigned step = 0; step < 1000 && !vm.halted(); ++step) vm.step();
  CHECK(vm.halted());
  CHECK(vm.output == std::vector<int>{19});
}

TEST_CASE("属性图：归约先后、每次回填、形参与局部变量偏移逐一关联") {
  for (const auto fixture : {"branch_loop"sv, "fact_recursive"sv, "nested_call"sv,
                             "m3/call_args"sv, "m3/nested_control"sv}) {
    const auto result = p5_test::compile_fixture(fixture, Profile::Advanced);
    CHECK(result.bottom_up_equal && result.attribute_graph);
    if (!result.module || !result.attribute_graph) continue;
    const auto tree = build_parse_tree(result.recorded_events, result.tokens);
    const auto& graph = *result.attribute_graph;
    check_graph(result, tree, graph);
    CHECK(attribute_graph_dot(graph).find("style=dashed") != std::string::npos ||
          result.bottom_up_ledger.empty());
    const auto both = dump_json(result, std::array{"annotated_tree"sv, "attribute_graph"sv});
    CHECK(both.find(R"("annotated_tree":{"nodes":[)") != std::string::npos);
    CHECK(both.find(R"("attribute_graph":{"attributes":[)") != std::string::npos);
    if (!result.bottom_up_ledger.empty()) {
      CHECK(both.find(R"("is_backpatch":true,"patch":{"seq":)") != std::string::npos);
    }
  }
}

TEST_CASE("属性视图：需要高级档和事件录制") {
  for (const auto view : {"annotated_tree"sv, "attribute_graph"sv}) {
    CompileResult result;
    result.events_recorded = true;
    try {
      dump_json(result, std::array{view});
      CHECK(false);
    } catch (const std::invalid_argument& error) {
      CHECK(std::string_view(error.what()).find("advanced") != std::string_view::npos);
    }
    result.profile = Profile::Advanced;
    result.events_recorded = false;
    try {
      dump_json(result, std::array{view});
      CHECK(false);
    } catch (const std::invalid_argument& error) {
      CHECK(std::string_view(error.what()).find("record_events") != std::string_view::npos);
    }
    result.events_recorded = true;
    const auto json = dump_json(result, std::array{view});
    CHECK(json.ends_with(":[]}"));
  }
}

}  // namespace
