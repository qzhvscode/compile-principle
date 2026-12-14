#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

#include "../../src/backend/module.hpp"
#include "../../src/explain/diag_catalog.hpp"
#include "../../src/pipeline/explain.hpp"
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

std::string repo_file(const std::filesystem::path& name) {
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
  std::ifstream in(root / name, std::ios::binary);
  if (!in) throw std::runtime_error("找不到契约文件 " + name.string());
  return {std::istreambuf_iterator<char>{in}, {}};
}

TEST_CASE("诊断百科：编号、级别、中文说明及示例逐项对齐") {
  const auto docs = repo_file("docs/error-codes.md");
  const auto header = repo_file("include/pl0/diag.hpp");
  const std::regex row(R"(^\| E(\d+) \| ([^|]+) \| ([^|]+) \| (.+) \|\r?$)");
  const std::regex declared(R"(constexpr\s+DiagCode\s+\w+\s*=\s*(\d+)\s*;)");
  std::set<DiagCode> documented;
  std::istringstream lines(docs);
  std::size_t count = 0;
  for (std::string line; std::getline(lines, line);) {
    std::smatch match;
    if (!std::regex_match(line, match, row)) continue;
    const auto code = static_cast<DiagCode>(std::stoi(match[1].str()));
    CHECK(documented.insert(code).second);
    const auto entry = explain_code(code);
    CHECK(entry.has_value());
    if (!entry) continue;
    ++count;
    CHECK_EQ(severity_name(entry->severity), match[2].str());
    CHECK_EQ(entry->title, match[3].str());
    CHECK_EQ(entry->example, match[4].str());
    CHECK(!entry->rule.empty() && !entry->hint.empty());
    if (entry->title.starts_with('S')) CHECK_EQ(entry->rule, entry->title.substr(0, 3));
  }
  CHECK_EQ(count, diag_catalog().size());
  std::size_t declared_count = 0;
  for (auto it = std::sregex_iterator(header.begin(), header.end(), declared);
       it != std::sregex_iterator{}; ++it) {
    const auto code = static_cast<DiagCode>(std::stoi((*it)[1].str()));
    CHECK(documented.contains(code) && explain_code(code).has_value());
    ++declared_count;
  }
  CHECK(declared_count > 0);
  CHECK(!explain_code(9999));
  CHECK(explain_code_text(9999).find("未登记") != std::string::npos);
}

std::vector<std::string_view> snapshots(std::string_view markdown) {
  constexpr std::string_view open = "\x60\x60\x60text\n";
  std::vector<std::string_view> values;
  for (auto i = markdown.find(open); i != std::string_view::npos; i = markdown.find(open, i)) {
    i += open.size();
    const auto end = markdown.find("\x60\x60\x60", i);
    if (end == std::string_view::npos) throw std::logic_error("手算文本缺少结束围栏");
    values.push_back(markdown.substr(i, end - i));
    i = end + 3;
  }
  return values;
}

TEST_CASE("按位置讲解：递归阶乘的五份手算讲解逐字节一致") {
  const auto result = p5_test::compile_fixture("fact_recursive", Profile::Advanced);
  const auto document = p5_test::read_fixture("m4/explain_fact", "expected-explain.md");
  const auto expected = snapshots(document);
  const std::array<std::pair<std::uint32_t, std::uint32_t>, 5> points{
      {{11, 10}, {7, 26}, {7, 21}, {7, 20}, {14, 1}}};
  CHECK_EQ(expected.size(), points.size());
  for (std::size_t i = 0; i < points.size(); ++i) {
    const auto [line, col] = points[i];
    const auto report = pipeline::explain_at(result, line, col);
    CHECK_EQ(explain_text(report), expected.at(i));
  }
}

TEST_CASE("按位置讲解：四个 M0 样例的直接溯源与逐条祖先遍历一致") {
  for (const auto name : {"arithmetic", "branch_loop", "nested_call", "fact_recursive"}) {
    const auto result = p5_test::compile_fixture(name, Profile::Advanced);
    if (!result.module) continue;
    for (std::size_t i = 0; i < result.tokens.size(); ++i) {
      const auto& token = result.tokens[i];
      if (token.kind != TokenKind::Ident) continue;
      const auto report = pipeline::explain_at(result, token.range.begin.line, token.range.begin.col);
      CHECK(report.token == i);
      CHECK_EQ(report.query.offset, token.range.begin.offset);
      std::set<std::pair<SymId, std::uint32_t>> want, seen, direct;
      for (const auto& function : result.module->functions) {
        for (std::uint32_t q = 0; q < function.code.size(); ++q) {
          const auto ancestors = result.registry.ancestors(function.code[q].prov);
          if (std::ranges::find(ancestors, token.prov) != ancestors.end()) want.emplace(function.proc, q);
        }
      }
      for (const auto& q : report.quads) {
        CHECK(seen.emplace(q.proc, q.index).second);
        if (q.relation == "direct") direct.emplace(q.proc, q.index);
      }
      CHECK(direct == want);
    }
  }
}

TEST_CASE("按位置讲解：D 后端指令与实际 VM 步，以及注册表补充和去重") {
  auto result = p5_test::compile_fixture("fact_recursive", Profile::Advanced);
  if (!result.module) return;
  const auto program = backend::compile_module(*result.module, {result.sources});
  std::vector<DownstreamRecord> records;
  for (std::uint32_t i = 0; i < program.code.size(); ++i) {
    const auto& instr = program.code[i];
    const auto line = instr.line > 0 ? std::optional{static_cast<std::uint32_t>(instr.line)} : std::nullopt;
    records.push_back({Stage::PCode, i, to_string(instr), instr.prov, line});
  }
  std::istringstream data("3");
  backend::VM vm(program, data, {.history = true});
  while (!vm.halted() && vm.steps < 2000) {
    const auto pc = vm.p;
    const auto& instr = program.code.at(static_cast<std::size_t>(pc));
    vm.step();
    records.push_back({Stage::Run, static_cast<std::uint32_t>(vm.steps),
                       "pc=" + std::to_string(pc) + " " + to_string(instr), instr.prov, {}});
  }
  CHECK(vm.halted() && vm.output == std::vector{6});
  const auto report = pipeline::explain_at(result, 11, 10, records);
  const auto prov = result.module->functions.at(0).code.at(2).prov;
  const auto literal = std::ranges::find_if(report.downstream, [&](const DownstreamRecord& entry) {
    const auto& instr = program.code.at(entry.stage == Stage::PCode ? entry.index : 0);
    return entry.stage == Stage::PCode && entry.quad_prov == prov && entry.line == 11u &&
           instr.f == Op::LIT && instr.a == 10;
  });
  CHECK(literal != report.downstream.end());
  CHECK(std::ranges::any_of(report.downstream, [&](const DownstreamRecord& entry) {
    return entry.stage == Stage::Run && entry.quad_prov == prov && entry.text.starts_with("pc=");
  }));
  for (const auto& entry : report.downstream) {
    CHECK(std::ranges::any_of(report.quads, [&](const QuadFact& quad) {
      return quad.prov == entry.quad_prov;
    }));
  }

  const auto pcode = result.registry.add(Stage::PCode, std::nullopt, std::array{prov});
  const auto run = result.registry.add(Stage::Run, std::nullopt, std::array{pcode});
  const auto separate = result.module->functions.at(0).code.at(1).prov;
  result.registry.add(Stage::PCode, std::nullopt, std::array{separate});
  const auto automatic = pipeline::explain_at(result, 11, 10);
  CHECK_EQ(automatic.downstream.size(), std::size_t{2});
  if (automatic.downstream.size() != 2) return;
  CHECK_EQ(automatic.downstream[0].index, pcode);
  CHECK_EQ(automatic.downstream[1].index, run);
  CHECK_EQ(automatic.downstream[1].quad_prov, prov);
  CHECK(automatic.downstream[1].line == 11u);
  const DownstreamRecord detailed{Stage::PCode, pcode, "LIT 0,10", prov, 11, true};
  const auto merged = pipeline::explain_at(result, 11, 10, std::span(&detailed, 1));
  CHECK_EQ(merged.downstream.size(), std::size_t{2});
  CHECK_EQ(merged.downstream.at(0).text, detailed.text);
  CHECK(merged.downstream.at(0).from_registry);

  const DownstreamRecord external{Stage::PCode, pcode, "独立指令号", prov, 11};
  const pipeline::ExplainIndex reused(result, std::span(&external, 1));
  const auto collision = reused.explain_at(11, 10);
  CHECK_EQ(collision.downstream.size(), std::size_t{3});
  CHECK_EQ(collision.downstream.at(0).index, collision.downstream.at(1).index);
  CHECK(!collision.downstream.at(0).from_registry && collision.downstream.at(1).from_registry);
  CHECK_EQ(explain_json(collision), explain_json(reused.explain_at(11, 10)));
  CHECK(result.parse_tree && &reused.tree() == &*result.parse_tree);
  const auto recursive = reused.explain_at(7, 21);
  CHECK_EQ(explain_json(recursive), explain_json(pipeline::explain_at(result, 7, 21)));

  const auto json = explain_json(merged);
  for (const auto field : {"query", "token", "syntax_path", "ast_path", "symbol", "reference",
                           "quads", "downstream", "diags", "notes", "line", "col", "offset", "rule",
                           "range", "id", "name", "kind", "level", "value", "decl", "use",
                           "references", "reads", "calls", "assigned", "level_diff", "prov", "proc",
                           "index", "text", "relation", "patches", "stage", "quad_prov"}) {
    CHECK(json.find("\"" + std::string(field) + "\":") != std::string::npos);
  }
}

constexpr std::string_view kUnknownEvents = R"events(ENTER Prog
TOKEN program - 1:1-1:8
TOKEN IDENT demo 1:9-1:13
ACTION ProgramBegin 1:13
TOKEN ; - 1:13-1:14
ENTER Block
ENTER ConstOpt
EXIT ConstOpt
ENTER VarOpt
EXIT VarOpt
ENTER ProcOpt
EXIT ProcOpt
ACTION BlockReady 1:14
ENTER Body
TOKEN begin - 2:1-2:6
ENTER Statement
TOKEN write - 2:7-2:12
TOKEN ( - 2:12-2:13
ENTER WriteItem
ENTER Exp
ENTER SignOpt
EXIT SignOpt
ENTER Term
ENTER Factor
TOKEN IDENT missing 2:13-2:20
ACTION LoadName 2:20
EXIT Factor
ENTER MulTail
EXIT MulTail
EXIT Term
ACTION ApplySign 2:20
ENTER AddTail
EXIT AddTail
EXIT Exp
ACTION Write 2:20
EXIT WriteItem
ENTER WriteTail
EXIT WriteTail
TOKEN ) - 2:20-2:21
EXIT Statement
ENTER StatementTail
EXIT StatementTail
TOKEN end - 2:22-2:25
EXIT Body
EXIT Block
TOKEN EOF - 3:1-3:1
ACTION ProgramEnd 3:1
EXIT Prog
)events";

constexpr std::string_view kImmutableEvents = R"events(ENTER Prog
TOKEN program - 1:1-1:8
TOKEN IDENT demo 1:9-1:13
ACTION ProgramBegin 1:13
TOKEN ; - 1:13-1:14
ENTER Block
ENTER ConstOpt
TOKEN const - 2:1-2:6
ENTER ConstItem
TOKEN IDENT n 2:7-2:8
TOKEN := - 2:9-2:11
TOKEN INTEGER 1 2:12-2:13
ACTION DeclareConst 2:13
EXIT ConstItem
ENTER ConstTail
EXIT ConstTail
EXIT ConstOpt
ENTER VarOpt
EXIT VarOpt
ENTER ProcOpt
EXIT ProcOpt
ACTION BlockReady 2:13
ENTER Body
TOKEN begin - 3:1-3:6
ENTER Statement
TOKEN read - 3:7-3:11
TOKEN ( - 3:11-3:12
ENTER ReadItem
TOKEN IDENT n 3:12-3:13
ACTION Read 3:13
EXIT ReadItem
ENTER ReadTail
EXIT ReadTail
TOKEN ) - 3:13-3:14
EXIT Statement
ENTER StatementTail
EXIT StatementTail
TOKEN end - 3:15-3:18
EXIT Body
EXIT Block
TOKEN EOF - 4:1-4:1
ACTION ProgramEnd 4:1
EXIT Prog
)events";

TEST_CASE("按位置讲解：错误程序保留事件路径和目录说明") {
  const auto unknown = repo_file("tests/cases/errors/e3001_undeclared/prog.pl0");
  const auto immutable = repo_file("tests/cases/errors/e3003_not_writable/prog.pl0");
  auto first = p5_test::compile_events(unknown, kUnknownEvents, Profile::Advanced);
  const auto absent = pipeline::explain_at(first, 2, 13);
  CHECK(!first.module && absent.token && !absent.syntax_path.empty() && !absent.symbol);
  CHECK_EQ(absent.diags.size(), std::size_t{1});
  CHECK(absent.diags.at(0).code == diag_code::kUndeclaredName);
  CHECK(explain_text(absent).find("S01 未声明的名字") != std::string::npos);

  // 在同一词前追加恢复事件，路径必须来自事件栈，即使具体分析树和 AST 不再可用。
  const auto hit = std::ranges::find_if(first.recorded_events, [&](const RecordedEvent& event) {
    return event.kind == EventKind::Token && event.token == absent.token;
  });
  CHECK(hit != first.recorded_events.end());
  if (hit != first.recorded_events.end()) {
    const auto range = hit->range;
    first.recorded_events.insert(hit, {EventKind::Error, 2001, range, kNoProv, std::nullopt});
    const auto recovered = pipeline::explain_at(first, 2, 13);
    CHECK(recovered.syntax_path.size() == absent.syntax_path.size() && recovered.ast_path.empty());
    CHECK(recovered.syntax_path.back().first == NontermId::Factor);
  }

  const auto second = p5_test::compile_events(immutable, kImmutableEvents, Profile::Advanced);
  CHECK_EQ(second.failed_bindings.size(), std::size_t{1});
  CHECK_EQ(second.failed_bindings[0].code, diag_code::kNotWritable);
  const auto rejected = pipeline::explain_at(second, 3, 12);
  CHECK(!second.module && rejected.token && rejected.symbol && !rejected.reference);
  CHECK(!rejected.syntax_path.empty());
  CHECK_EQ(rejected.diags.size(), std::size_t{1});
  CHECK(rejected.diags.at(0).code == diag_code::kNotWritable);
  if (rejected.symbol) {
    CHECK(rejected.symbol->kind == SymKind::Const && rejected.symbol->value == 1);
    CHECK_EQ(rejected.symbol->name, "n");
  }
  const auto json = explain_json(rejected);
  for (const auto field : {"code", "severity", "message", "message_en", "notes", "fixes",
                           "catalog", "title", "example", "hint"}) {
    CHECK(json.find("\"" + std::string(field) + "\":") != std::string::npos);
  }
  CHECK(explain_text(rejected).find("S03 赋值或输入目标不可写") != std::string::npos);

  auto y = unknown;
  y.replace(y.find("missing"), 7, "y");
  const auto und = p5_test::compile_events(y, kUnknownEvents, Profile::Advanced);
  const auto y_report = pipeline::explain_at(und, 2, 13);
  CHECK(!y_report.symbol && y_report.diags.at(0).code == diag_code::kUndeclaredName);
  auto k = immutable;
  k.replace(k.find("const n") + 6, 1, "k");
  k.replace(k.find("read(n)") + 5, 1, "k");
  const auto constant = p5_test::compile_events(k, kImmutableEvents, Profile::Advanced);
  const auto k_report = pipeline::explain_at(constant, 3, 12);
  CHECK(k_report.symbol && k_report.symbol->name == "k" && k_report.symbol->value == 1);
}

TEST_CASE("按位置讲解：同文件左闭右开与 EOF，档位和事件录制前置条件") {
  const SourceRange word{7, {2, 3, 5}, {2, 4, 6}};
  const SourceRange end{7, {2, 8, 10}, {2, 8, 10}};
  const std::array tokens{Token{TokenKind::Ident, "x", 0, word}, Token{TokenKind::Eof, "", 0, end}};
  auto diagnostic = Diag{};
  diagnostic.code = diag_code::kExpectedRParen;
  diagnostic.range = end;
  const std::array diags{diagnostic};
  const ExplainInputs inputs{tokens, {}, nullptr, nullptr, nullptr, nullptr, {}, {}, {}, diags, {}};
  CHECK(explain_at(inputs, 7, 2, 3).notes.empty());
  CHECK(explain_at(inputs, 7, 2, 4).notes == std::vector<std::string>{"按左侧最近单词解释"});
  CHECK(!explain_at(inputs, 7, 2, 2).token);
  CHECK(!explain_at(inputs, 8, 2, 3).token);
  CHECK(!explain_at(inputs, 7, 2, 9).token);
  CHECK(explain_at(inputs, 7, 2, 8).token == std::size_t{0});
  CHECK_EQ(explain_at(inputs, 7, 2, 8).diags.size(), std::size_t{1});

  const ExplainInputs no_tokens{{}, {}, nullptr, nullptr, nullptr, nullptr, {}, {}, {}, diags, {}};
  const auto only_diag = explain_at(no_tokens, 7, 2, 8);
  CHECK(!only_diag.token && only_diag.syntax_path.empty() && only_diag.quads.empty());
  CHECK_EQ(only_diag.diags.size(), std::size_t{1});

  pipeline::CompileResult result;
  for (const auto profile : {Profile::Basic, Profile::Advanced}) {
    result.profile = profile;
    try {
      pipeline::explain_at(result, 1, 1);
      CHECK(false);
    } catch (const std::invalid_argument& error) {
      const auto required = profile == Profile::Basic ? "advanced" : "record_events";
      CHECK(std::string_view(error.what()).find(required) != std::string_view::npos);
    }
  }
  CHECK(explain_code(diag_code::kUndeclaredName).has_value());
  CHECK(explain_code_text(diag_code::kUndeclaredName).find("E3001") != std::string::npos);
}

}  // namespace
