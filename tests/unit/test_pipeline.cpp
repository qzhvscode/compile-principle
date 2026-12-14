#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <vector>

#include "../../src/backend/module.hpp"
#include "../../src/ir/ir_json.hpp"
#include "../../src/pipeline/dump_json.hpp"
#include "../../src/sema/sema_json.hpp"
#include "../../src/vm/vm.hpp"
#include "check.hpp"

namespace pl0::pipeline {
void validate_attribute_alignment(CompileResult& result);
}

namespace {

using namespace pl0;
using namespace pl0::pipeline;
using namespace std::string_view_literals;

constexpr std::array kWebViews{"symtab"sv, "xref"sv, "quad"sv, "backpatch"sv};
constexpr std::array kAllViews{"events"sv, "symtab"sv, "xref"sv, "quad"sv, "backpatch"sv, "prov"sv};
constexpr std::array kCommonViews{"events"sv, "symtab"sv, "xref"sv, "quad"sv, "backpatch"sv, "prov"sv,
                                  "postfix"sv, "triples"sv, "indirect_triples"sv, "parse_tree"sv, "ast"sv};
constexpr std::array kAdvancedViews{"backpatch_bottom_up"sv, "reductions"sv};

std::filesystem::path fixture(std::string_view name, std::string_view file) {
  const auto cases = std::filesystem::path(__FILE__).parent_path().parent_path() / "cases";
  if (name.starts_with("../")) name.remove_prefix(3);
  return name.find('/') == std::string_view::npos ? cases / "m0" / name / file : cases / name / file;
}

std::string read(std::string_view name, std::string_view file) {
  std::ifstream input(fixture(name, file), std::ios::binary);
  if (!input) throw std::runtime_error("找不到基准文件");
  return {std::istreambuf_iterator<char>{input}, {}};
}

template <typename Id, typename Name>
std::uint16_t find_id(std::string_view text, Name name) {
  for (std::uint16_t id = 1; id < static_cast<std::uint16_t>(Id::Count_); ++id) {
    if (name(static_cast<Id>(id)) == text) return id;
  }
  throw std::logic_error("基准事件的名字未登记");
}

std::string action_label(ActionId id) {
  std::string label;
  bool upper = true;
  for (const char ch : action_name(id).substr(1)) {
    if (ch == '_') {
      upper = true;
      continue;
    }
    label += upper ? static_cast<char>(ch - 'a' + 'A') : ch;
    upper = false;
  }
  return label;
}

class BaselineParser final : public ParserEngine {
 public:
  explicit BaselineParser(std::string_view events) : events_(events) {}

  void parse(TokenStream& tokens, EventSink& sink, DiagSink&) override {
    token_ids.clear();
    std::istringstream script(events_);
    std::optional<Token> lookahead;
    SourceRange last{};
    struct Frame {
      SourceRange entry;
      std::size_t tokens_before;
    };
    std::vector<Frame> frames;
    for (std::string line; std::getline(script, line);) {
      std::istringstream row(line);
      std::string kind, name;
      row >> kind >> name;
      if ((kind == "ENTER" || kind == "TOKEN") && !lookahead) lookahead = tokens.next();
      if (kind == "ENTER") {
        const auto& range = lookahead->range;
        const SourceRange anchor{range.file, range.begin, range.begin};
        frames.push_back({anchor, token_ids.size()});
        sink.on_event({EventKind::Enter, find_id<NontermId>(name, nonterm_name), nullptr, anchor});
      } else if (kind == "TOKEN") {
        const auto& token = *lookahead;
        CHECK_EQ(token_kind_name(token.kind), name);
        token_ids.push_back(token.prov);
        last = {token.range.file, token.range.end, token.range.end};
        sink.on_event({EventKind::Token, 0, &token, token.range, token.prov});
        lookahead.reset();
      } else if (kind == "ACTION") {
        sink.on_event({EventKind::Action, find_id<ActionId>(name, action_label), nullptr, last});
      } else if (kind == "EXIT") {
        const auto frame = frames.back();
        frames.pop_back();
        const auto anchor = token_ids.size() == frame.tokens_before ? frame.entry : last;
        sink.on_event({EventKind::Exit, find_id<NontermId>(name, nonterm_name), nullptr, anchor});
      } else {
        throw std::logic_error("M0 基准包含未知事件");
      }
    }
  }

  std::vector<ProvId> token_ids;

 private:
  std::string events_;
};

std::string operand_text(Operand operand) {
  switch (operand.kind) {
    case Operand::Kind::None: return "-";
    case Operand::Kind::Sym: return "s" + std::to_string(operand.value);
    case Operand::Kind::Temp: return "t" + std::to_string(operand.value);
    case Operand::Kind::Const:
    case Operand::Kind::QuadIndex: return std::to_string(operand.value);
    case Operand::Kind::Label: break;
  }
  throw std::logic_error("M0 基准包含未知操作数");
}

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
  // 阶乘手算文档先列过程体，其余文档与模块一样先列主程序。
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

void check_token_origins(const CompileResult& result, const std::vector<ProvId>& token_ids) {
  std::size_t lexer_tokens = 0;
  for (const auto& record : result.registry.records()) {
    if (record.stage != Stage::Token) continue;
    CHECK(lexer_tokens < token_ids.size());
    if (lexer_tokens < token_ids.size()) CHECK_EQ(record.id, token_ids[lexer_tokens]);
    ++lexer_tokens;
  }
  CHECK_EQ(lexer_tokens, token_ids.size());
  for (const auto& fn : result.module->functions) {
    for (const auto& quad : fn.code) {
      const auto ancestors = result.registry.ancestors(quad.prov);
      CHECK(std::any_of(ancestors.begin(), ancestors.end(), [&](ProvId id) {
        return result.registry.at(id).stage == Stage::Token &&
               std::binary_search(token_ids.begin(), token_ids.end(), id);
      }));
    }
  }
}

void check_vm(const CompileResult& result, std::string_view input, const std::vector<int>& expected) {
  const auto program = backend::compile_module(*result.module, {result.sources});
  std::istringstream data{std::string{input}};
  backend::VM vm(program, data);
  for (unsigned steps = 0; !vm.halted() && steps < 10000; ++steps) vm.step();
  CHECK(vm.halted());
  CHECK(vm.output == expected);
}

TEST_CASE("管线：四份 M0 手算事件、四元式、JSON、溯源与 VM 实跑一致") {
  for (const auto name : {"arithmetic"sv, "branch_loop"sv, "nested_call"sv, "fact_recursive"sv}) {
    const auto source = read(name, "prog.pl0");
    const auto expected_events = read(name, "expected-events.txt");
    BaselineParser parser(expected_events);
    const auto result = compile_source(source, parser, {.record_events = true, .validate_events = true});
    CHECK(result.diags.empty());
    CHECK(result.violations.empty());
    CHECK_EQ(result.events_text, expected_events);
    CHECK(result.executable && result.module);
    if (!result.module) continue;
    compare_quads(name, *result.module);
    check_token_origins(result, parser.token_ids);

    const auto symtab = sema::symtab_json(result.symbols, result.hidden);
    const auto xref = sema::xref_json(result.xref);
    const auto dump = dump_json(result, kWebViews);
    CHECK_EQ(dump, read(name, "expected-dump.json"));
    CHECK(dump.find("\"symtab\":" + symtab + ",\"xref\":" + xref) != std::string::npos);

    const auto advanced = compile_source(
        source, parser, {.profile = Profile::Advanced, .record_events = true, .validate_events = true});
    CHECK_EQ(advanced.executable, result.executable);
    CHECK(advanced.diags.empty() && advanced.violations.empty());
    CHECK_EQ(advanced.events_text, result.events_text);
    CHECK(!result.bottom_up_equal);
    CHECK(result.bottom_up_ledger.empty() && result.reductions.empty());
    CHECK(advanced.bottom_up_equal && !advanced.reductions.empty());
    const auto basic_dump = dump_json(result, kCommonViews);
    const auto advanced_dump = dump_json(advanced, kCommonViews);
    constexpr auto basic_header = R"({"version":1,"profile":"basic")"sv;
    constexpr auto advanced_header = R"({"version":1,"profile":"advanced")"sv;
    CHECK(basic_dump.starts_with(basic_header));
    CHECK(advanced_dump.starts_with(advanced_header));
    CHECK_EQ(basic_dump.substr(basic_header.size()), advanced_dump.substr(advanced_header.size()));
    const auto teaching = dump_json(advanced, kAdvancedViews);
    CHECK(teaching.find("\"backpatch_bottom_up\":[") != std::string::npos);
    CHECK(teaching.find("\"rule\":\"Prog\"") != std::string::npos);
    CHECK(teaching.find("\"stack_after\":1") != std::string::npos);
    CHECK(teaching.find("\"@program_end\"") != std::string::npos);
    CHECK(basic_dump.find("\"postfix\":[{\"proc\":0") != std::string::npos);
    CHECK(basic_dump.find("\"triples\":[{\"proc\":0") != std::string::npos);
    CHECK(basic_dump.find("\"indirect_triples\":[{\"proc\":0") != std::string::npos);
    CHECK(basic_dump.find("\"origins\":[{") != std::string::npos);

    if (name == "fact_recursive") {
      check_vm(result, "3", {6});
      check_vm(result, "0", {1});
      check_vm(result, "1", {1});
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

TEST_CASE("档位契约与管线：严格解析参数，按请求选择视图") {
  static_assert(profile_name(Profile::Basic) == "basic");
  static_assert(profile_name(Profile::Advanced) == "advanced");
  CHECK(parse_profile("basic") == Profile::Basic);
  CHECK(parse_profile("advanced") == Profile::Advanced);
  for (auto bad : {"", "Basic", " advanced", "advanced ", "other"}) CHECK(!parse_profile(bad));

  CompileResult failed;
  failed.events_recorded = true;
  failed.ledger.emplace_back();
  const auto empty = dump_json(failed, kAllViews);
  CHECK_EQ(empty, R"({"version":1,"profile":"basic","events":[],"symtab":[],"xref":[],"quad":[],"backpatch":[],"prov":[]})");
  CHECK_EQ(dump_json(CompileResult{}, {}), R"({"version":1,"profile":"basic"})");
  for (const auto view : kAdvancedViews) {
    try {
      dump_json(failed, std::array{view});
      CHECK(false);
    } catch (const std::invalid_argument& error) {
      CHECK(std::string_view(error.what()).find("advanced") != std::string_view::npos);
    }
  }
  failed.profile = Profile::Advanced;
  CHECK_EQ(dump_json(failed, kAdvancedViews),
           R"({"version":1,"profile":"advanced","backpatch_bottom_up":[],"reductions":[]})");
  for (auto unknown : {"tokens"sv, "unknown"sv, "events"sv}) {
    try {
      dump_json(CompileResult{}, std::array{unknown});
      CHECK(false);
    } catch (const std::invalid_argument&) {
      CHECK(true);
    }
  }
}

TEST_CASE("管线：双路径差异定位首条四元式或符号") {
  const auto source = read("arithmetic", "prog.pl0");
  BaselineParser parser(read("arithmetic", "expected-events.txt"));
  auto result = compile_source(source, parser, {.profile = Profile::Advanced});
  CHECK(result.module && result.bottom_up_equal);
  if (!result.module) return;

  auto reduced = *result.module;
  reduced.functions.at(0).code.at(1).a1 = Operand::constant(42);
  record_ir_comparison(result, reduced);
  CHECK(!result.bottom_up_equal);
  CHECK_EQ(result.violations.size(), std::size_t{1});
  CHECK(result.violations.back().message.find("proc 0 四元式 1") != std::string::npos);
  const auto& range = result.sources.at(result.module->functions.at(0).code.at(1).prov);
  CHECK_EQ(result.violations.back().range.begin.offset, range.begin.offset);

  reduced.symbols.at(1).offset += 1;
  record_ir_comparison(result, reduced);
  CHECK(result.violations.back().message.find("符号 s1 (x)") != std::string::npos);
}

TEST_CASE("管线：运行时核对属性节点的编号及规则") {
  const auto source = read("branch_loop", "prog.pl0");
  BaselineParser parser(read("branch_loop", "expected-events.txt"));
  for (const bool out_of_range : {false, true}) {
    auto result = compile_source(source, parser, {.profile = Profile::Advanced, .record_events = true});
    CHECK(result.attribute_graph && result.violations.empty());
    if (!result.attribute_graph) continue;
    const auto tree = explain::build_parse_tree(result.recorded_events, result.tokens);
    result.attribute_graph->add(out_of_range ? tree.size() : 0, "offset", "3");
    validate_attribute_alignment(result);
    CHECK(!result.attribute_graph);
    CHECK_EQ(result.violations.size(), std::size_t{1});
    if (!result.violations.empty()) {
      const auto& message = result.violations.back().message;
      CHECK(message.find(out_of_range ? "超出分析树范围" : "规则不匹配") != std::string::npos);
    }
  }
}

class SkippingParser final : public ParserEngine {
 public:
  void parse(TokenStream& tokens, EventSink& sink, DiagSink& diags) override {
    const auto skipped = tokens.next();
    auto diag = Diag{};
    diag.code = diag_code::kUnexpectedToken;
    diag.range = skipped.range;
    diags.report(diag);
    sink.on_event({EventKind::Error, diag.code, nullptr, diag.range});
    const auto matched = tokens.next();
    sink.on_event({EventKind::Token, 0, &matched, matched.range, matched.prov});
    const auto eof = tokens.next();
    const auto again = tokens.next();
    CHECK(eof.kind == TokenKind::Eof);
    CHECK_EQ(eof.prov, again.prov);
  }
};

TEST_CASE("管线：词法诊断阻止执行，事件单词下标包含恢复跳过的词") {
  SkippingParser parser;
  const auto result = compile_source("! begin end", parser, {.file = 7, .record_events = true});
  CHECK(!result.executable && !result.module);
  CHECK_EQ(result.diags.size(), std::size_t{2});
  if (result.diags.size() == 2) {
    CHECK_EQ(result.diags[0].code, diag_code::kInvalidCharacter);
    CHECK_EQ(result.diags[0].range.file, 7u);
  }
  const auto json = dump_json(result, std::array{"events"sv, "prov"sv});
  CHECK(json.find(R"("kind":"Error","id":2001,"token":null)") != std::string::npos);
  CHECK(json.find(R"("kind":"Token","id":0,"token":1,"range":{"file":7)") != std::string::npos);
  CHECK(json.find(R"("stage":"token")") != std::string::npos);
  CHECK(json.find("\"quad\"") == std::string::npos);
  CHECK(result.violations.empty());

  BaselineParser clean(read("arithmetic", "expected-events.txt"));
  const auto lexical = compile_source("!" + read("arithmetic", "prog.pl0"), clean);
  CHECK(!lexical.executable && !lexical.module);
  const auto advanced_error = compile_source("!" + read("arithmetic", "prog.pl0"), clean,
                                             {.profile = Profile::Advanced});
  CHECK(!advanced_error.bottom_up_equal && advanced_error.reductions.empty());
  CHECK_EQ(advanced_error.diags.size(), lexical.diags.size());
  CHECK_EQ(lexical.diags.size(), std::size_t{1});
  CHECK(lexical.events_text.empty() && lexical.recorded_events.empty());
}

}  // namespace

namespace p5_test {

pl0::pipeline::CompileResult compile_events(std::string_view source, std::string_view events,
                                            pl0::Profile profile) {
  BaselineParser parser(events);
  return compile_source(source, parser,
                        {.profile = profile, .record_events = true, .validate_events = true});
}

void replay_events(std::string_view events, TokenStream& tokens, EventSink& sink, DiagSink& diags) {
  BaselineParser parser(events);
  parser.parse(tokens, sink, diags);
}

pl0::pipeline::CompileResult compile_fixture(std::string_view name, pl0::Profile profile) {
  const auto source = read(name, "prog.pl0");
  const auto events = read(name, "expected-events.txt");
  auto result = compile_events(source, events, profile);
  CHECK_EQ(result.events_text, events);
  CHECK(result.diags.empty() && result.violations.empty() && result.module);
  if (result.module && std::filesystem::exists(fixture(name, "expected-quads.md"))) {
    compare_quads(name, *result.module);
  }
  return result;
}

std::string read_fixture(std::string_view name, std::string_view file) { return read(name, file); }

}  // namespace p5_test
