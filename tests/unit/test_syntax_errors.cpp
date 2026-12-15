#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../src/explain/event_tools.hpp"
#include "../../src/fuzz/mutate.hpp"
#include "../../src/lex/lexer.hpp"
#include "../../src/parse/ll1_parser.hpp"
#include "../../src/parse/opg_parser.hpp"
#include "../../src/parse/recursive_descent.hpp"
#include "../../src/parse/slr_parser.hpp"
#include "../../src/pipeline/pipeline.hpp"
#include "check.hpp"

namespace {
using namespace pl0;
namespace fs = std::filesystem;

const auto kCases = fs::path(__FILE__).parent_path().parent_path() / "cases";

std::string read_text(const fs::path& file) {
  std::ifstream input(file, std::ios::binary);
  return {std::istreambuf_iterator<char>{input}, {}};
}

class Diagnostics final : public DiagSink {
 public:
  void report(Diag diag) override { values.push_back(std::move(diag)); }
  std::vector<Diag> values;
};

class Tokens final : public TokenStream {
 public:
  Tokens(std::string_view text, DiagSink& diags) : lexer_(text, names_, diags) {}
  Token next() override { return lexer_.next(); }

 private:
  NameTable names_;
  Lexer lexer_;
};

struct Engines {
  parse::RecursiveDescentParser rd;
  parse::LL1Parser ll1;
  parse::SLRParser slr;
  parse::OPGParser opg;
  std::array<ParserEngine*, 4> all{&rd, &ll1, &slr, &opg};
};

bool consistent_message(const Diag& diag) {
  constexpr std::string_view prefix = "期待 ";
  constexpr std::string_view separator = "，读到 ";
  const std::string_view message = diag.message;
  const auto split = message.find(separator);
  return message.starts_with(prefix) && split != message.npos &&
         message.substr(prefix.size(), split - prefix.size()) != message.substr(split + separator.size());
}

}  // namespace

TEST_CASE("语法错误语料：14 个编号各至少两例，四引擎的诊断和事件契约一致") {
  Engines engines;
  std::array<int, 14> counts{};
  const std::regex codes(R"("diags"\s*:\s*\[\s*(20[0-9]{2})\s*\])");
  for (const auto& entry : fs::directory_iterator(kCases / "errors" / "syntax")) {
    if (!entry.is_directory()) continue;
    const auto source = read_text(entry.path() / "prog.pl0");
    const auto meta = read_text(entry.path() / "meta.json");
    std::smatch match;
    if (!std::regex_search(meta, match, codes)) {
      CHECK(false);
      continue;
    }
    const int code = std::stoi(match[1].str());
    if (code < 2001 || code > 2014) {
      CHECK(false);
      continue;
    }
    ++counts[static_cast<std::size_t>(code - 2001)];
    std::vector<Diag> baseline;
    for (auto* parser : engines.all) {
      Diagnostics diags;
      Tokens tokens(source, diags);
      explain::EventValidator events(source, {.allow_skipped_tokens_after_error = true});
      parser->parse(tokens, events, diags);
      for (const auto& violation : events.finish()) {
        std::cerr << entry.path().filename() << "：" << violation.message << '\n';
        CHECK(false);
      }
      CHECK_EQ(diags.values.size(), std::size_t{1});
      if (diags.values.size() != 1) {
        for (const auto& d : diags.values) {
          std::cerr << entry.path().filename() << " E" << d.code << ' ' << d.message << '\n';
        }
        continue;
      }
      CHECK_EQ(diags.values.front().code, code);
      CHECK(consistent_message(diags.values.front()));
      if (baseline.empty()) baseline = diags.values;
      const auto& want = baseline.front();
      const auto& actual = diags.values.front();
      CHECK_EQ(actual.range.begin.line, want.range.begin.line);
      CHECK_EQ(actual.range.begin.col, want.range.begin.col);
      CHECK_EQ(actual.range.begin.offset, want.range.begin.offset);
      CHECK_EQ(actual.range.end.offset, want.range.end.offset);
      CHECK_EQ(actual.message, want.message);
    }
  }
  for (int count : counts) CHECK(count >= 2);
}

TEST_CASE("语法恢复：跳过坏表达式后继续检查下一条语句") {
  constexpr std::string_view source = "program p; var x begin x := * 1; write(missing) end";
  Engines engines;
  for (auto* parser : engines.all) {
    const auto result = pipeline::compile_source(source, *parser, {.record_events = true});
    std::set<DiagCode> codes;
    for (const auto& diag : result.diags) codes.insert(diag.code);
    CHECK(codes.contains(diag_code::kExpectedExpression));
    CHECK(codes.contains(diag_code::kUndeclaredName));
    CHECK(!result.executable);

    Diagnostics diags;
    Tokens tokens(source, diags);
    explain::EventValidator events(source, {.allow_skipped_tokens_after_error = true});
    parser->parse(tokens, events, diags);
    CHECK(events.finish().empty());
  }
}

TEST_CASE("语法消息：3000 个变体的四引擎期待项与超前词不矛盾") {
  Engines engines;
  const auto source = read_text(kCases / "m0" / "arithmetic" / "prog.pl0");
  CHECK(!source.empty());
  for (std::uint32_t seed = 1; seed <= 3000; ++seed) {
    const auto mutant = fuzz::mutate_once(source, seed * 7919U);
    for (auto* parser : engines.all) {
      const auto result = pipeline::compile_source(mutant.text, *parser);
      for (const auto& diag : result.diags) {
        if (diag.code >= 2001 && diag.code <= 2014) CHECK(consistent_message(diag));
      }
    }
  }
}

TEST_CASE("语法恢复：后续词法错误不会抢在首条语法诊断之前") {
  constexpr std::string_view source = "program p; var x begin x = 1; write(x @) end";
  Engines engines;
  for (auto* parser : engines.all) {
    const auto result = pipeline::compile_source(source, *parser, {.record_events = true});
    CHECK_EQ(result.diags.size(), std::size_t{2});
    if (result.diags.size() != 2) continue;
    CHECK_EQ(result.diags[0].code, diag_code::kExpectedAssign);
    CHECK_EQ(result.diags[1].code, diag_code::kInvalidCharacter);
    CHECK(result.diags[0].range.begin.offset < result.diags[1].range.begin.offset);
  }
}

TEST_CASE("递归下降：十万条并列语句的 StatementTail 能完整退出") {
  // 流式验证所有 Enter/Exit 的配对和位置，避免保存整份事件流。
  std::string source = "program p; begin write(1)";
  for (int i = 1; i < 100000; ++i) source += ";write(1)";
  source += " end";
  Diagnostics diags;
  Tokens tokens(source, diags);
  explain::EventValidator events(source);
  parse::RecursiveDescentParser parser;
  parser.parse(tokens, events, diags);
  CHECK(diags.values.empty());
  CHECK(events.finish().empty());
}
