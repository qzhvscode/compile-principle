// tests/unit/test_parse.cpp —— 递归下降引擎（引擎①）的单元测试。
//
// 验收标准（主审 a/rd-parser）：
//   1. tests/cases/m0/ 下 4 份 expected-events.txt 必须逐字节相同
//      （用 pl0::explain::EventRecorder 录制）；
//   2. EventValidator 零违规；
//   3. 经过 pipeline::compile_source 得到的四元式与 expected-quads.md 一致，
//      送 D 的 VM 运行输出正确。
//
// 额外验证：
//   * 与主线已有的严格解析器（表驱动预测分析）事件流逐条相同 —— 这是对拍
//     （独创点①）的第一对：两份独立实现，必须给出同一串事件。
//   * 悬空 else 归最近的 if。
//   * 出错时的诊断编号与位置。

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/backend/module.hpp"
#include "../../src/backend/strict_parser.hpp"
#include "../../src/parse/recursive_descent.hpp"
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
  if (!input) throw std::runtime_error("找不到基准文件");
  return {std::istreambuf_iterator<char>{input}, {}};
}

std::string operand_text(Operand operand) {
  switch (operand.kind) {
    case Operand::Kind::None: return "-";
    case Operand::Kind::Sym: return "s" + std::to_string(operand.value);
    case Operand::Kind::Temp: return "t" + std::to_string(operand.value);
    case Operand::Kind::Const:
    case Operand::Kind::QuadIndex: return std::to_string(operand.value);
    case Operand::Kind::Label: break;
  }
  throw std::logic_error("基准包含未知操作数");
}

/// 从 expected-quads.md 读出手算四元式，与模块里的逐条比对。
void compare_quads(std::string_view name, const Module& module) {
  using Q = QOp;
  const std::map<Q, std::string_view> names = {
      {Q::Enter, "Enter"}, {Q::Assign, "Assign"}, {Q::Mul, "Mul"},     {Q::Add, "Add"},
      {Q::Write, "Write"}, {Q::Ret, "Ret"},       {Q::JLt, "JLt"},     {Q::Jmp, "Jmp"},
      {Q::Odd, "Odd"},     {Q::Jz, "Jz"},         {Q::Param, "Param"}, {Q::Call, "Call"},
      {Q::Div, "Div"}, {Q::JLe, "JLe"},     {Q::Sub, "Sub"},       {Q::Read, "Read"},   {Q::JGt, "JGt"},
  };
  const std::regex row(R"(^\|\s*(?:[^|]*\|\s*)?(\d+)\s*\|\s*(\(\w+, [^,]+, [^,]+, [^)]+\)))");
  std::vector<std::string> expected;
  std::istringstream document(read(name, "expected-quads.md"));
  for (std::string line; std::getline(document, line);) {
    std::smatch match;
    if (std::regex_search(line, match, row)) expected.push_back(match[1].str() + " " + match[2].str());
  }

  std::vector<std::string> actual;
  for (std::size_t i = 0; i < module.functions.size(); ++i) {
    const auto fn = name == "fact_recursive" ? module.functions.size() - 1 - i : i;
    const auto& code = module.functions[fn].code;
    for (std::size_t j = 0; j < code.size(); ++j) {
      const auto& quad = code[j];
      std::ostringstream text;
      text << j << " (" << names.at(quad.op) << ", " << operand_text(quad.a1) << ", "
           << operand_text(quad.a2) << ", " << operand_text(quad.res) << ')';
      actual.push_back(text.str());
    }
  }
  CHECK_EQ(actual.size(), expected.size());
  for (std::size_t i = 0; i < std::min(actual.size(), expected.size()); ++i) {
    CHECK_EQ(actual[i], expected[i]);
  }
}

/// 把模块编译成 P-code 交给 D 的虚拟机跑，比对输出。
void check_vm(const CompileResult& result, std::string_view input, const std::vector<int>& expected) {
  const auto program = backend::compile_module(*result.module, {result.sources});
  std::istringstream data{std::string{input}};
  backend::VM vm(program, data);
  for (unsigned steps = 0; !vm.halted() && steps < 10000; ++steps) vm.step();
  CHECK(vm.halted());
  CHECK(vm.output == expected);
}

std::vector<std::string> action_sequence(const CompileResult& result) {
  std::vector<std::string> sequence;
  for (const auto& event : result.recorded_events) {
    if (event.kind != EventKind::Action) continue;
    const std::string_view name = action_name(static_cast<ActionId>(event.id));
    if (name.starts_with("@if_")) sequence.emplace_back(name);
  }
  return sequence;
}

bool has_error(const CompileResult& result) {
  return std::any_of(result.diags.begin(), result.diags.end(),
                     [](const Diag& d) { return d.severity == Severity::Error; });
}

}  // namespace

TEST_CASE("递归下降：四份 M0 基准的事件流逐字节相同、零违规、四元式与 VM 一致") {
  for (const auto name : kCases) {
    const auto source = read(name, "prog.pl0");
    const auto expected = read(name, "expected-events.txt");

    parse::RecursiveDescentParser parser;
    const auto result =
        compile_source(source, parser, {.record_events = true, .validate_events = true});

    CHECK(result.diags.empty());
    CHECK(result.violations.empty());
    CHECK_EQ(result.events_text, expected);
    CHECK(result.executable && result.module);
    if (!result.module) continue;

    compare_quads(name, *result.module);

    if (name == "fact_recursive") {
      check_vm(result, "3", {6});
      check_vm(result, "0", {1});
      check_vm(result, "11", {0});
    } else if (name == "arithmetic") {
      check_vm(result, "", {7});
    } else if (name == "branch_loop") {
      check_vm(result, "", {0, 1, 0});
    } else {
      check_vm(result, "", {6});
    }
  }
}

TEST_CASE("递归下降：与主线严格解析器的事件流逐条相同（对拍第一对）") {
  for (const auto name : kCases) {
    const auto source = read(name, "prog.pl0");

    parse::RecursiveDescentParser recursive;
    const auto mine =
        compile_source(source, recursive, {.record_events = true, .validate_events = true});

    backend::StrictParser table;
    const auto theirs = compile_source(source, table, {.record_events = true, .validate_events = true});

    CHECK_EQ(mine.events_text, theirs.events_text);
    CHECK_EQ(mine.recorded_events.size(), theirs.recorded_events.size());
    for (std::size_t i = 0; i < std::min(mine.recorded_events.size(), theirs.recorded_events.size());
         ++i) {
      CHECK(mine.recorded_events[i].kind == theirs.recorded_events[i].kind);
      CHECK_EQ(mine.recorded_events[i].id, theirs.recorded_events[i].id);
    }
  }
}

TEST_CASE("递归下降：悬空 else 归最近的 if") {
  // 外层 if 没有 else，内层 if 拿走 else。
  const std::string source =
      "program p;\nvar x\nbegin\n  if x = 1 then if x = 2 then write(1) else write(2)\nend\n";

  parse::RecursiveDescentParser parser;
  const auto result = compile_source(source, parser, {.record_events = true, .validate_events = true});
  CHECK(result.diags.empty());
  CHECK(result.violations.empty());

  const auto sequence = action_sequence(result);
  const std::vector<std::string> expected{"@if_then", "@if_then", "@if_else", "@if_end", "@if_end"};
  CHECK_EQ(sequence.size(), expected.size());
  for (std::size_t i = 0; i < std::min(sequence.size(), expected.size()); ++i) {
    CHECK_EQ(sequence[i], expected[i]);
  }
}

TEST_CASE("递归下降：出错时给出正确的诊断编号与位置") {
  struct Case {
    std::string_view source;
    DiagCode code;
    std::uint32_t line;
  };
  const std::array cases{
      // 过程头缺右括号后的分号
      Case{"program p;\nprocedure q()\nbegin\nend\nbegin\nend\n", diag_code::kExpectedSemicolon, 3},
      // 赋值号右边不是表达式
      Case{"program p;\nvar x\nbegin\n  x := ;\nend\n", diag_code::kExpectedExpression, 4},
      // 程序块缺 end
      Case{"program p;\nvar x\nbegin\n  write(x)\n", diag_code::kExpectedEnd, 5},
      // 两条语句之间缺分号：严格文法的语句分隔符只出现在 StatementTail 里，
      // 少了它就只能期待 end，报的是「期待 end」而不是「期待 ;」。
      Case{"program p;\nvar x\nbegin\n  x := 1\n  write(x)\nend\n", diag_code::kExpectedEnd, 5},
  };
  for (const auto& item : cases) {
    parse::RecursiveDescentParser parser;
    const auto result = compile_source(item.source, parser, {.record_events = true});
    CHECK(!result.diags.empty());
    if (result.diags.empty()) continue;
    CHECK_EQ(result.diags.front().code, item.code);
    CHECK_EQ(result.diags.front().range.begin.line, item.line);
  }
}

TEST_CASE("递归下降：过程声明在过程体之前，过程体之后不接多余分号") {
  // 合法写法：内层过程声明在外层过程的 body 之前（Block = ConstOpt VarOpt ProcOpt Body），
  // 每一层过程各自有一个 body，主程序再有一个。
  // 注意 Body -> 'begin' Statement StatementTail 'end' 里的 Statement 是必需的，
  // 空的 begin/end 不合法；r 声明在 q 的体内，主程序看不见它，只有 q 能调用。
  const std::string nested =
      "program p;\nprocedure q();\nprocedure r();\nbegin\n  call r\nend\nbegin\n  call q\nend\nbegin\n"
      "  call q\nend\n";
  {
    parse::RecursiveDescentParser parser;
    const auto result = compile_source(nested, parser, {.record_events = true, .validate_events = true});
    CHECK(!has_error(result));
    CHECK(result.violations.empty());
    CHECK(result.executable);
  }

  // 经典写法里过程体后面跟一个分号：严格模式不接受。
  // ProcTail 的 ';' 是「分隔下一个过程声明」用的，后面没有过程时它无处可去。
  const std::string trailing =
      "program p;\nprocedure q();\nbegin\n  write(1)\nend;\nbegin\n  call q\nend\n";
  {
    parse::RecursiveDescentParser parser;
    const auto result = compile_source(trailing, parser, {.record_events = true});
    CHECK(!result.diags.empty());
  }
}
