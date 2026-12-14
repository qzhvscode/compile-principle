// tests/unit/test_coverage_repair.cpp —— 产生式覆盖率（C02）与代价最小修复（⑩）。

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/lex/lexer.hpp"
#include "../../src/lex/name_table.hpp"
#include "../../src/parse/coverage.hpp"
#include "../../src/parse/recursive_descent.hpp"
#include "../../src/parse/repair.hpp"
#include "check.hpp"

namespace {

using namespace pl0;
using namespace pl0::parse;

class Collector final : public DiagSink {
 public:
  void report(Diag diag) override {
    if (diag.severity == Severity::Error || diag.severity == Severity::Fatal) ++errors;
  }
  int errors = 0;
};

class LexerStream final : public TokenStream {
 public:
  explicit LexerStream(Lexer& lexer) : lexer_(lexer) {}
  Token next() override { return lexer_.next(); }

 private:
  Lexer& lexer_;
};

std::string read_text(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>{input}, {}};
}

std::vector<std::filesystem::path> corpus() {
  std::vector<std::filesystem::path> files;
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path() / "cases";
  std::error_code error;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(root, error)) {
    if (entry.is_regular_file() && entry.path().filename() == "prog.pl0") {
      files.push_back(entry.path());
    }
  }
  std::sort(files.begin(), files.end());
  return files;
}

/// 跑一个程序，返回它自己的覆盖率统计；语法有错返回 std::nullopt。
std::optional<ProductionCoverage> coverage_of(std::string_view source) {
  NameTable names;
  Collector diags;
  Lexer lexer(source, names, diags);
  LexerStream stream(lexer);
  RecursiveDescentParser parser;
  ProductionCoverage coverage;
  parser.parse(stream, coverage, diags);
  if (diags.errors > 0) return std::nullopt;
  return coverage;
}

}  // namespace

TEST_CASE("覆盖率：全部用例合计 100% 产生式覆盖（合规 C02 的证据）") {
  ProductionCoverage total;
  std::size_t files = 0;
  for (const auto& file : corpus()) {
    const auto part = coverage_of(read_text(file));
    if (!part) continue;  // 语法有错的负例只走半条事件流，不计入
    total.merge(*part);
    ++files;
  }
  CHECK(files >= 20);
  CHECK_EQ(total.covered(), total.total());
  CHECK_EQ(total.unmatched(), std::size_t{0});
}

TEST_CASE("覆盖率：单个程序只覆盖一小部分产生式（统计确实在区分）") {
  const auto part = coverage_of(
      "program p;\nvar x\nbegin\n  x := 1\nend\n");
  CHECK(part.has_value());
  if (!part) return;
  CHECK(part->covered() > 0);
  CHECK(part->covered() < part->total());
  CHECK_EQ(part->unmatched(), std::size_t{0});
}

TEST_CASE("代价最小修复：缺分号时首选「插入 ;」，且改完确实无错") {
  const std::string source = "program p;\nvar x\nbegin\n  x := 1\n  write(x)\nend\n";
  CHECK(syntax_check(source).errors > 0);

  const auto suggestions = suggest_repairs(source);
  CHECK(!suggestions.empty());
  if (suggestions.empty()) return;

  const auto& best = suggestions.front();
  CHECK_EQ(best.remaining_errors, 0);
  CHECK_EQ(best.cost, 1);
  CHECK(!best.edits.empty());
  CHECK(best.edits.front().kind == RepairEdit::Kind::Insert);
  CHECK_EQ(best.edits.front().text, std::string("; "));
  CHECK_EQ(syntax_check(best.source).errors, 0);

  // 所有建议都必须真的让分析器变好（不是猜的）。
  for (const auto& suggestion : suggestions) {
    const auto check = syntax_check(suggestion.source);
    CHECK(check.errors < syntax_check(source).errors);
  }
}

TEST_CASE("代价最小修复：拼错关键字时建议替换成正确的关键字") {
  const std::string source = "program p;\nvar x\nbegin\n  x := 1;\n  writ(x)\nend\n";
  const auto suggestions = suggest_repairs(source);
  CHECK(!suggestions.empty());
  bool found = false;
  for (const auto& suggestion : suggestions) {
    for (const auto& edit : suggestion.edits) {
      if (edit.description.find("'write'") != std::string::npos) found = true;
    }
    if (suggestion.remaining_errors == 0) CHECK_EQ(syntax_check(suggestion.source).errors, 0);
  }
  CHECK(found);
}

TEST_CASE("代价最小修复：合法程序不给建议，垃圾输入不崩") {
  CHECK(suggest_repairs("program p;\nvar x\nbegin\n  x := 1\nend\n").empty());

  const std::string junk = "@@@ {{{ )))\n";
  const auto suggestions = suggest_repairs(junk);
  CHECK(suggestions.size() <= 3);  // 有界
  for (const auto& suggestion : suggestions) {
    CHECK(syntax_check(suggestion.source).errors <= syntax_check(junk).errors);
  }
}
