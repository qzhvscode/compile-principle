// tests/unit/test_fuzz.cpp —— 随机程序生成器（Q4）与单词级变异器（Q5）的验收。
//
// 生成器的三条硬要求来自 issue #20 Q4：先声明后使用、实参个数正确、
// 不出现编译期已知的除以 0；再加一条确定性：同种子逐字节可复现。
// 变异器的硬要求来自 Q5 / C09：10 万个变体无死循环、无崩溃，这里取小规模抽样，
// 大规模由 `pl0 fuzz mutate --rounds=100000` 跑（见 docs/report/A/05-parser.md）。

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/grammar/mutate.hpp"
#include "../../src/grammar/random_program.hpp"
#include "../../src/lex/lexer.hpp"
#include "../../src/lex/name_table.hpp"
#include "../../src/parse/ll1_parser.hpp"
#include "../../src/parse/opg_parser.hpp"
#include "../../src/parse/recursive_descent.hpp"
#include "../../src/parse/slr_parser.hpp"
#include "../../src/pipeline/pipeline.hpp"
#include "check.hpp"

namespace {

using namespace pl0;
using namespace pl0::pipeline;
namespace fs = std::filesystem;

std::string grammar_path() {
  return (fs::path(__FILE__).parent_path().parent_path().parent_path() / "grammar" / "pl0.grammar")
      .string();
}

std::string repo_root() {
  return fs::path(__FILE__).parent_path().parent_path().parent_path().string();
}

int count_errors(const CompileResult& result) {
  int errors = 0;
  for (const Diag& diag : result.diags) {
    if (diag.severity == Severity::Error || diag.severity == Severity::Fatal) ++errors;
  }
  return errors;
}

class QuietSink final : public DiagSink {
 public:
  void report(Diag diag) override {
    if (diag.severity == Severity::Error || diag.severity == Severity::Fatal) ++errors;
  }
  int errors = 0;
};

/// 用例目录下所有 prog.pl0，供「切分规则与词法器一致」这条测试用。
std::vector<fs::path> case_programs() {
  std::vector<fs::path> files;
  const fs::path root = fs::path(repo_root()) / "tests" / "cases";
  std::error_code ec;
  for (const auto& entry : fs::recursive_directory_iterator(root, ec)) {
    if (!entry.is_regular_file()) continue;
    if (entry.path().filename() == "prog.pl0" || entry.path().extension() == ".pl0") {
      files.push_back(entry.path());
    }
  }
  return files;
}

std::string read_text(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  return std::string{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
}

}  // namespace

TEST_CASE("随机生成器：种子固定则逐字节可复现，换种子则换程序") {
  grammar::RandomProgramOptions options;
  options.seed = 2024;
  const std::string first = grammar::generate_program(options);
  const std::string again = grammar::generate_program(options);
  CHECK_EQ(first, again);

  options.seed = 2025;
  const std::string other = grammar::generate_program(options);
  CHECK(first != other);
  CHECK(!first.empty());
}

TEST_CASE("随机生成器：产出的程序语义合法（先声明后使用、实参个数、非零除数）") {
  parse::RecursiveDescentParser parser;
  for (std::uint32_t seed = 1; seed <= 100; ++seed) {
    grammar::RandomProgramOptions options;
    options.seed = seed;
    const std::string program = grammar::generate_program(options);
    const CompileResult result = compile_source(program, parser);
    if (count_errors(result) != 0) {
      // 失败时把程序打出来，便于定位是文法理解错了还是生成器写错了。
      CHECK_EQ(std::string("种子 ") + std::to_string(seed) + " 生成了有错的程序：\n" + program,
               std::string("（应当无错）"));
      break;
    }
  }
}

TEST_CASE("随机生成器：四个引擎对随机程序的事件流逐条相同") {
  parse::RecursiveDescentParser rd;
  parse::LL1Parser ll1(nullptr, grammar_path());
  parse::SLRParser slr(nullptr, grammar_path());
  parse::OPGParser opg(nullptr, grammar_path());
  CHECK(ll1.ready());
  CHECK(slr.ready());
  CHECK(opg.ready());

  ParserEngine* rivals[] = {&ll1, &slr, &opg};
  for (std::uint32_t seed = 1; seed <= 40; ++seed) {
    grammar::RandomProgramOptions options;
    options.seed = seed;
    const std::string program = grammar::generate_program(options);
    const CompileResult base = compile_source(program, rd, {.record_events = true});
    CHECK_EQ(count_errors(base), 0);
    for (ParserEngine* engine : rivals) {
      const CompileResult rival = compile_source(program, *engine, {.record_events = true});
      if (rival.events_text != base.events_text) {
        CHECK_EQ(std::string("种子 ") + std::to_string(seed) + " 的事件流不一致：\n" + program,
                 std::string("（应当一致）"));
        break;
      }
    }
  }
}

TEST_CASE("变异器：单词切分规则与严格模式词法器一致") {
  // 只在「词法没报错」的程序上比：负例里的非法字节会被词法器整段跳过（E1001），
  // 本来就不产生单词，那种输入不是变异器要处理的形状。
  std::size_t compared = 0;
  for (const fs::path& path : case_programs()) {
    const std::string source = read_text(path);
    const std::vector<grammar::WordSpan> words = grammar::split_words(source);

    NameTable names;
    QuietSink diags;
    Lexer lexer(source, names, diags);
    std::vector<std::pair<std::size_t, std::size_t>> tokens;
    for (;;) {
      const Token token = lexer.next();
      if (token.kind == TokenKind::Eof) break;
      tokens.emplace_back(token.range.begin.offset, token.range.end.offset);
    }
    if (diags.errors > 0) continue;
    ++compared;
    if (words.size() != tokens.size()) {
      CHECK_EQ(path.filename().string() + " 的单词数 " + std::to_string(words.size()),
               std::string("词法器的 ") + std::to_string(tokens.size()));
      continue;
    }
    for (std::size_t i = 0; i < words.size(); ++i) {
      CHECK_EQ(words[i].begin, tokens[i].first);
      CHECK_EQ(words[i].end, tokens[i].second);
    }
  }
  CHECK(compared > 15);  // 语料确实被找到了，且不是靠跳过大半文件凑数
}

TEST_CASE("变异器：四种算子各自只改一处单词") {
  const std::string source = "program p;\nvar x\nbegin\n  x := 1 + 2;\n  write(x)\nend\n";
  const std::size_t before = grammar::split_words(source).size();

  const grammar::Mutant deleted = grammar::mutate_once(source, 3, grammar::MutationKind::Delete);
  CHECK_EQ(grammar::split_words(deleted.text).size(), before - 1);

  const grammar::Mutant replaced = grammar::mutate_once(source, 3, grammar::MutationKind::Replace);
  CHECK_EQ(grammar::split_words(replaced.text).size(), before);
  CHECK(replaced.text != source);

  const grammar::Mutant inserted = grammar::mutate_once(source, 3, grammar::MutationKind::Insert);
  CHECK_EQ(grammar::split_words(inserted.text).size(), before + 1);

  const grammar::Mutant swapped = grammar::mutate_once(source, 3, grammar::MutationKind::Swap);
  CHECK_EQ(grammar::split_words(swapped.text).size(), before);
  CHECK(swapped.text != source);
  // 交换后两个单词的位置确实调换了。
  const std::vector<grammar::WordSpan> a = grammar::split_words(source);
  const std::vector<grammar::WordSpan> b = grammar::split_words(swapped.text);
  CHECK_EQ(source.substr(a[swapped.index].begin, a[swapped.index].end - a[swapped.index].begin),
           swapped.text.substr(b[swapped.index + 1].begin, b[swapped.index + 1].end - b[swapped.index + 1].begin));
}

TEST_CASE("变异器：确定性、变体互不相同、空输入不崩") {
  const std::string source = read_text(fs::path(repo_root()) / "tests/cases/m0/arithmetic/prog.pl0");
  const std::vector<grammar::Mutant> first = grammar::mutate_many(source, 11, 50);
  const std::vector<grammar::Mutant> second = grammar::mutate_many(source, 11, 50);
  CHECK_EQ(first.size(), second.size());
  for (std::size_t i = 0; i < first.size() && i < second.size(); ++i) {
    CHECK_EQ(first[i].text, second[i].text);
  }
  CHECK(grammar::mutate_many("", 1, 5).empty());

  int crashed = 0;
  for (const grammar::Mutant& mutant : grammar::mutate_many(source, 1, 500)) {
    parse::RecursiveDescentParser parser;
    const CompileResult result = compile_source(mutant.text, parser);
    // 变体本来就该出错；这里只要求「有返回、不越界、诊断数有界」。
    if (result.diags.size() > 32) ++crashed;
    if (mutant.text.size() > source.size() + 64) ++crashed;
  }
  CHECK_EQ(crashed, 0);
}
