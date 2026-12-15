// tests/unit/test_parse_engines.cpp —— 表驱动 LL(1) 引擎（引擎②）与对拍。
//
// 验收标准（主审 a/engines-ll1-slr-opg）：
//   引擎②用 FIRST/SELECT 算出的预测表、统一的显式栈推进，与引擎①（递归下降，
//   手写候选式选择）是两份独立实现。它们对同样的输入必须给出**逐条相同**的事件流
//   和**同一条**诊断 —— 这是对拍（独创点①）第二对的核心。
//
// 对拍契约（docs/contracts.md §5.9）：
//   1. 合法程序：事件流逐条完全相同（Token / Enter / Exit / Action 的种类、
//      顺序、内容全部一致）；
//   2. 错误程序：在同一位置报同一条诊断（编号、行列一致）。

#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>

#include "../../src/backend/module.hpp"
#include "../../src/backend/strict_parser.hpp"
#include "../../src/parse/ll1_parser.hpp"
#include "../../src/parse/opg_parser.hpp"
#include "../../src/parse/recursive_descent.hpp"
#include "../../src/parse/slr_parser.hpp"
#include "../../src/pipeline/pipeline.hpp"
#include "../../src/vm/vm.hpp"
#include "check.hpp"

namespace {

using namespace pl0;
using namespace pl0::pipeline;
using namespace std::string_view_literals;

constexpr std::array kCases{"arithmetic"sv, "branch_loop"sv, "nested_call"sv, "fact_recursive"sv};

std::filesystem::path fixture(std::string_view name, std::string_view file) {
  const auto cases = std::filesystem::path(__FILE__).parent_path().parent_path() / "cases";
  return cases / "m0" / name / file;
}

std::string read(std::string_view name, std::string_view file) {
  std::ifstream input(fixture(name, file), std::ios::binary);
  return {std::istreambuf_iterator<char>{input}, {}};
}

/// 文法文件的绝对路径（不依赖 cwd，ctest 下 cwd 不是仓库根）。
std::string grammar_path() {
  return (std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
          "grammar" / "pl0.grammar")
      .string();
}

struct Pair {
  parse::RecursiveDescentParser recursive;
  parse::LL1Parser ll1;
  parse::SLRParser slr;
  parse::OPGParser opg;
  explicit Pair()
      : ll1(nullptr, grammar_path()),
        slr(nullptr, grammar_path()),
        opg(nullptr, grammar_path()) {}
};

CompileResult run_recursive(Pair& pair, std::string_view source) {
  return compile_source(source, pair.recursive, {.record_events = true, .validate_events = true});
}

CompileResult run_ll1(Pair& pair, std::string_view source) {
  return compile_source(source, pair.ll1, {.record_events = true, .validate_events = true});
}

CompileResult run_slr(Pair& pair, std::string_view source) {
  return compile_source(source, pair.slr, {.record_events = true, .validate_events = true});
}

CompileResult run_opg(Pair& pair, std::string_view source) {
  return compile_source(source, pair.opg, {.record_events = true, .validate_events = true});
}

/// 断言两份结果的事件流文本与首条诊断（若有）逐条一致。
void assert_same_events(const CompileResult& a, const CompileResult& b) {
  CHECK_EQ(a.events_text, b.events_text);
  CHECK_EQ(a.recorded_events.size(), b.recorded_events.size());
  for (std::size_t i = 0; i < std::min(a.recorded_events.size(), b.recorded_events.size()); ++i) {
    CHECK(a.recorded_events[i].kind == b.recorded_events[i].kind);
    CHECK_EQ(a.recorded_events[i].id, b.recorded_events[i].id);
  }
}

/// 断言两份结果的首条诊断（编号+位置）逐条一致。
/// 对拍契约（docs/contracts.md §5.9）：合法程序事件流逐条相同；
/// 错误程序的首条语法诊断须同编号、同位置；恢复路径允许不同。
void assert_same_diag(const CompileResult& a, const CompileResult& b) {
  CHECK_EQ(a.diags.size(), b.diags.size());
  if (a.diags.empty() || b.diags.empty()) return;
  CHECK_EQ(a.diags.front().code, b.diags.front().code);
  CHECK_EQ(a.diags.front().range.begin.line, b.diags.front().range.begin.line);
  CHECK_EQ(a.diags.front().range.begin.col, b.diags.front().range.begin.col);
}

}  // namespace

TEST_CASE("引擎②：四份 M0 基准与引擎①事件流逐条相同（对拍第二对）") {
  for (const auto name : kCases) {
    const auto source = read(name, "prog.pl0");
    const auto expected = read(name, "expected-events.txt");

    Pair pair;
    const auto mine = run_recursive(pair, source);
    const auto theirs = run_ll1(pair, source);

    // 引擎②单独也要满足：零违规、事件文本与基准逐字节相同。
    CHECK(theirs.diags.empty());
    CHECK(theirs.violations.empty());
    CHECK_EQ(theirs.events_text, expected);

    assert_same_events(mine, theirs);
  }
}

TEST_CASE("引擎②：语法错误时与引擎①报同一条诊断（编号与位置一致）") {
  struct Case {
    std::string_view source;
    DiagCode code;
    std::uint32_t line;
  };
  const std::array cases{
      // 赋值号右边不是表达式
      Case{"program p;\nvar x\nbegin\n  x := ;\nend\n", diag_code::kExpectedExpression, 4},
      // 程序块缺 end
      Case{"program p;\nvar x\nbegin\n  write(x)\n", diag_code::kExpectedEnd, 5},
      // 两条语句之间缺分号
      Case{"program p;\nvar x\nbegin\n  x := 1\n  write(x)\nend\n", diag_code::kExpectedEnd, 5},
      // 过程头缺右括号后的分号
      Case{"program p;\nprocedure q()\nbegin\nend\nbegin\nend\n", diag_code::kExpectedSemicolon, 3},
      // 空 begin/end（Statement 必需）
      Case{"program p;\nbegin\nend\n", diag_code::kExpectedStatement, 3},
  };
  for (const auto& item : cases) {
    Pair pair;
    const auto mine = run_recursive(pair, item.source);
    const auto theirs = run_ll1(pair, item.source);

    assert_same_diag(mine, theirs);

    // 引擎②单独也要给出正确编号与位置。
    CHECK(!theirs.diags.empty());
    if (theirs.diags.empty()) continue;
    CHECK_EQ(theirs.diags.front().code, item.code);
    CHECK_EQ(theirs.diags.front().range.begin.line, item.line);
  }
}

TEST_CASE("引擎②：悬空 else 归最近的 if（与引擎①一致）") {
  const std::string source =
      "program p;\nvar x\nbegin\n  if x = 1 then if x = 2 then write(1) else write(2)\nend\n";

  Pair pair;
  const auto mine = run_recursive(pair, source);
  const auto theirs = run_ll1(pair, source);

  CHECK(theirs.diags.empty());
  assert_same_events(mine, theirs);
}

TEST_CASE("引擎②：文法加载失败时报错且不崩") {
  parse::LL1Parser parser(nullptr, "no-such-grammar-file");
  CHECK(!parser.ready());
  CHECK(!parser.error().empty());
}

// ---------------------------------------------------------------------------
// 引擎③（SLR(1)，自底向上）对拍。
//
// 契约（docs/contracts.md §5.9）：对同一合法输入比较规范事件（种类、编号、
// 范围和词法内容），忽略指针与溯源编号（prov）。自底向上引擎先建树、再按规范
// 先序重放，事件流的种类/编号/范围/词法内容应与引擎①（递归下降）逐条一致。
//
// 这里验证合法程序的规范事件，语法负例和恢复验证见 test_syntax_errors.cpp。
// ---------------------------------------------------------------------------

TEST_CASE("引擎③：四份 M0 基准与引擎①事件流逐条一致（对拍第三对）") {
  for (const auto name : kCases) {
    const auto source = read(name, "prog.pl0");
    const auto expected = read(name, "expected-events.txt");

    Pair pair;
    const auto mine = run_recursive(pair, source);
    const auto theirs = run_slr(pair, source);

    // 引擎③单独也要满足：零违规、事件文本与基准逐字节相同（文本不含 prov）。
    CHECK(theirs.diags.empty());
    CHECK(theirs.violations.empty());
    CHECK_EQ(theirs.events_text, expected);

    assert_same_events(mine, theirs);
  }
}

TEST_CASE("引擎③：悬空 else 归最近的 if（与引擎①一致）") {
  const std::string source =
      "program p;\nvar x\nbegin\n  if x = 1 then if x = 2 then write(1) else write(2)\nend\n";

  Pair pair;
  const auto mine = run_recursive(pair, source);
  const auto theirs = run_slr(pair, source);

  CHECK(theirs.diags.empty());
  assert_same_events(mine, theirs);
}

TEST_CASE("引擎③：文法加载失败时报错且不崩") {
  parse::SLRParser parser(nullptr, "no-such-grammar-file");
  CHECK(!parser.ready());
  CHECK(!parser.error().empty());
}

// ---------------------------------------------------------------------------
// 引擎④（算符优先，自底向上）对拍。
//
// 引擎④是「表达式子分析器」：非表达式部分复用递归下降，表达式部分用 FIRSTVT/
// LASTVT 算出的优先关系表驱动算符优先栈。同样「建树 → 规范先序重放」，事件流
// 的 kind/id/range/词法内容与引擎①（递归下降）逐条一致（对拍第四对）。
// ---------------------------------------------------------------------------

TEST_CASE("引擎④：四份 M0 基准与引擎①事件流逐条一致（对拍第四对）") {
  for (const auto name : kCases) {
    const auto source = read(name, "prog.pl0");
    const auto expected = read(name, "expected-events.txt");

    Pair pair;
    const auto mine = run_recursive(pair, source);
    const auto theirs = run_opg(pair, source);

    CHECK(theirs.diags.empty());
    CHECK(theirs.violations.empty());
    CHECK_EQ(theirs.events_text, expected);

    assert_same_events(mine, theirs);
  }
}

TEST_CASE("引擎④：悬空 else 归最近的 if（与引擎①一致）") {
  const std::string source =
      "program p;\nvar x\nbegin\n  if x = 1 then if x = 2 then write(1) else write(2)\nend\n";

  Pair pair;
  const auto mine = run_recursive(pair, source);
  const auto theirs = run_opg(pair, source);

  CHECK(theirs.diags.empty());
  assert_same_events(mine, theirs);
}

TEST_CASE("引擎④：文法加载失败时报错且不崩") {
  parse::OPGParser parser(nullptr, "no-such-grammar-file");
  CHECK(!parser.ready());
  CHECK(!parser.error().empty());
}

TEST_CASE("三种表驱动引擎脱离仓库仍复现算术基准") {
  const std::string source = read("arithmetic", "prog.pl0");
  const auto expected = read("arithmetic", "expected-events.txt");
  struct RestoreDirectory {
    std::filesystem::path original = std::filesystem::current_path();
    ~RestoreDirectory() { std::filesystem::current_path(original); }
  } restore;
  std::filesystem::current_path(std::filesystem::temp_directory_path());

  parse::RecursiveDescentParser rd;
  parse::LL1Parser ll1;
  parse::SLRParser slr;
  parse::OPGParser opg;
  CHECK(ll1.ready());
  CHECK(slr.ready());
  CHECK(opg.ready());
  const auto baseline = compile_source(source, rd, {.record_events = true});
  for (ParserEngine* engine : std::array<ParserEngine*, 3>{&ll1, &slr, &opg}) {
    const auto result = compile_source(source, *engine, {.record_events = true});
    CHECK_EQ(result.events_text, baseline.events_text);
    CHECK_EQ(result.events_text, expected);
    CHECK(result.executable && result.module.has_value());
    if (!result.module) continue;
    const auto code = backend::compile_module(*result.module);
    std::istringstream input;
    backend::VM machine(code, input);
    while (!machine.halted()) machine.step();
    CHECK(machine.output == std::vector<int>{7});
  }
}

TEST_CASE("engines.baseline 四引擎逐字节复现四份 M0 事件基准") {
  Pair engines;
  const std::array<ParserEngine*, 4> parsers{&engines.recursive, &engines.ll1, &engines.slr, &engines.opg};
  for (auto name : kCases) {
    const auto source = read(name, "prog.pl0");
    const auto expected = read(name, "expected-events.txt");
    CHECK(!source.empty() && !expected.empty());
    for (auto* parser : parsers) {
      // compile_source 用 EventRecorder 生成与命令管线相同的规范文本。
      const auto result = compile_source(source, *parser, {.record_events = true, .validate_events = true});
      CHECK(result.executable && result.diags.empty() && result.violations.empty());
      CHECK_EQ(result.events_text, expected);
    }
  }
}
