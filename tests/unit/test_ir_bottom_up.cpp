#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <sstream>
#include <utility>

#include "../../src/backend/module.hpp"
#include "../../src/ir/bottom_up.hpp"
#include "../../src/lex/lexer.hpp"
#include "../../src/lex/name_table.hpp"
#include "../../src/pipeline/pipeline.hpp"
#include "../../src/sema/sema_json.hpp"
#include "../../src/vm/vm.hpp"
#include "check.hpp"

namespace p5_test {
pl0::pipeline::CompileResult compile_events(std::string_view source, std::string_view events,
                                            pl0::Profile profile);
void replay_events(std::string_view events, pl0::TokenStream& tokens, pl0::EventSink& sink,
                   pl0::DiagSink& diags);
std::string read_fixture(std::string_view name, std::string_view file);
}

namespace {

using namespace pl0;
using namespace pl0::ir;

class TestTokens final : public TokenStream {
 public:
  TestTokens(std::string_view source, NameTable& names, DiagSink& diags)
      : lexer_(source, names, diags) {}
  Token next() override { return lexer_.next(); }

 private:
  Lexer lexer_;
};

class CollectedDiags final : public DiagSink {
 public:
  void report(Diag value) override { items.push_back(std::move(value)); }
  std::vector<Diag> items;
};

std::string ledger_text(std::span<const PatchEntry> ledger) {
  std::ostringstream out;
  const auto write_list = [&](std::span<const std::uint32_t> list) {
    out << '[';
    for (std::size_t i = 0; i < list.size(); ++i) {
      if (i > 0) out << ',';
      out << list[i];
    }
    out << ']';
  };
  for (const auto& step : ledger) {
    out << step.proc;
    switch (step.op) {
      case PatchOp::MakeList:
        out << " makelist ";
        write_list(step.sites);
        break;
      case PatchOp::Merge:
        out << " merge ";
        write_list(step.inputs.at(0));
        out << ' ';
        write_list(step.inputs.at(1));
        out << " = ";
        write_list(step.sites);
        break;
      case PatchOp::Backpatch:
        out << " backpatch ";
        write_list(step.sites);
        out << " -> " << step.target.value();
        break;
    }
    out << '\n';
  }
  return out.str();
}

void check_ledger(const Module& module, std::span<const PatchEntry> ledger) {
  using Site = std::pair<SymId, std::uint32_t>;
  std::set<Site> created, patched;
  std::map<SymId, const Function*> functions;
  for (const auto& fn : module.functions) functions.emplace(fn.proc, &fn);
  for (std::size_t i = 0; i < ledger.size(); ++i) {
    const auto& step = ledger[i];
    CHECK_EQ(step.seq, i);
    if (step.op == PatchOp::MakeList) {
      CHECK_EQ(step.sites.size(), std::size_t{1});
      CHECK(created.emplace(step.proc, step.sites.at(0)).second);
    } else if (step.op == PatchOp::Merge) {
      std::vector<std::uint32_t> expected;
      for (const auto& input : step.inputs) {
        for (const auto site : input) {
          CHECK(created.contains({step.proc, site}));
          CHECK(!patched.contains({step.proc, site}));
          if (std::find(expected.begin(), expected.end(), site) == expected.end()) {
            expected.push_back(site);
          }
        }
      }
      CHECK(step.sites == expected);
    } else {
      CHECK(step.target.has_value());
      CHECK_EQ(step.changes.size(), step.sites.size());
      const auto& code = functions.at(step.proc)->code;
      for (std::size_t j = 0; j < step.sites.size(); ++j) {
        const auto index = step.sites[j];
        const auto& change = step.changes.at(j);
        CHECK_EQ(change.index, index);
        CHECK(change.before.kind == Operand::Kind::None);
        CHECK(change.after.kind == Operand::Kind::QuadIndex);
        CHECK_EQ(change.after.value, static_cast<std::int64_t>(step.target.value()));
        CHECK(code.at(index).res.kind == change.after.kind);
        CHECK_EQ(code.at(index).res.value, change.after.value);
        CHECK(created.contains({step.proc, index}));
        CHECK(patched.emplace(step.proc, index).second);
      }
    }
  }
  CHECK(created == patched);
  for (const auto& fn : module.functions) {
    for (std::uint32_t i = 0; i < fn.code.size(); ++i) {
      const auto& q = fn.code[i];
      if (q.op < QOp::Jmp || q.op > QOp::Jz) continue;
      CHECK(q.res.kind == Operand::Kind::QuadIndex);
      CHECK(q.res.value >= 0 && static_cast<std::size_t>(q.res.value) < fn.code.size());
      // 只有直接发射的循环回边无需登记待回填位置。
      CHECK(patched.contains({fn.proc, i}) || (q.op == QOp::Jmp && q.res.value < i));
    }
  }
}

std::string semantic_symbols(std::vector<Symbol> symbols) {
  for (auto& symbol : symbols) symbol.prov = kNoProv;
  return sema::symtab_json(symbols, std::vector<bool>(symbols.size(), false));
}

std::vector<int> execute(const Module& module) {
  const auto code = backend::compile_module(module);
  std::istringstream input;
  backend::VM vm(code, input);
  for (int steps = 0; !vm.halted() && steps < 10000; ++steps) vm.step();
  CHECK(vm.halted());
  return vm.output;
}

TEST_CASE("自底向上：七用例逐条对拍、两份手算回填账本与嵌套控制流实跑") {
  constexpr std::array fixtures{
      "arithmetic", "branch_loop", "nested_call", "fact_recursive",
      "../m3/textbook_s23", "../m3/nested_control", "k_extra"};
  for (const std::string_view fixture : fixtures) {
    const bool extra = fixture == "k_extra";
    const auto path = extra ? "../m3/nested_control" : fixture;
    const auto source = p5_test::read_fixture(path, extra ? "extra.pl0" : "prog.pl0");
    const auto events = p5_test::read_fixture(path, extra ? "extra-events.txt" : "expected-events.txt");
    const auto top = p5_test::compile_events(source, events, Profile::Basic);
    CHECK(top.module && top.diags.empty() && top.violations.empty());
    CHECK_EQ(top.events_text, events);
    const auto advanced = p5_test::compile_events(source, events, Profile::Advanced);
    CHECK(advanced.bottom_up_equal && advanced.violations.empty());
    CHECK(advanced.diags.empty() && advanced.module);

    NameTable names;
    CollectedDiags diags;
    TestTokens tokens(source, names, diags);
    BottomUpTranslator bottom(names);
    p5_test::replay_events(events, tokens, bottom, diags);
    const auto module = bottom.finish();
    for (const auto& violation : bottom.violations()) {
      check::fail(__FILE__, __LINE__, std::string(fixture) + " " + violation.message);
    }
    CHECK(module && diags.items.empty());
    if (!module || !top.module) continue;
    CHECK(same_ir(*module, *top.module));
    CHECK_EQ(semantic_symbols(module->symbols), semantic_symbols(top.module->symbols));
    check_ledger(*top.module, top.ledger);
    check_ledger(*module, bottom.ledger());
    CHECK_EQ(ledger_text(advanced.bottom_up_ledger), ledger_text(bottom.ledger()));
    CHECK_EQ(advanced.reductions.size(), bottom.reductions().size());
    CHECK(!bottom.reductions().empty());
    const auto& last = bottom.reductions().back();
    CHECK(last.rule == NontermId::Prog);
    CHECK_EQ(last.after, std::size_t{1});

    if (fixture == "branch_loop" || fixture == "fact_recursive") {
      CHECK_EQ(ledger_text(bottom.ledger()),
               p5_test::read_fixture(fixture, "expected-backpatch-bottom-up.txt"));
    }
    if (fixture == "../m3/nested_control") {
      const std::vector<int> expected{5, 2};
      CHECK(execute(*module) == expected);
      CHECK(execute(*top.module) == expected);
    } else if (extra) {
      const std::vector<int> expected{-3, 6};
      CHECK(execute(*module) == expected);
    }
  }
}

TEST_CASE("自底向上：拒绝无效事件流，不发语言诊断") {
  NameTable names;
  BottomUpTranslator bottom(names);
  bottom.on_event({EventKind::Token, 0, nullptr, {}});
  CHECK(!bottom.finish());
  CHECK(!bottom.violations().empty());
  CHECK(bottom.reductions().empty());
}

}  // namespace
