// tests/unit/test_fuzz.cpp —— 随机程序生成器（Q4）与单词级变异器（Q5）的验收。
//
// 生成器的三条硬要求来自 issue #20 Q4：先声明后使用、实参个数正确、
// 不出现编译期已知的除以 0；再加一条确定性：同种子逐字节可复现。
// 变异器的硬要求来自 Q5 / C09：10 万个变体无死循环、无崩溃，这里取小规模抽样，
// 大规模由 `pl0 fuzz mutate --rounds=100000` 跑（见 docs/report/A/05-parser.md）。

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/fuzz/fuzz_command.hpp"
#include "../../src/fuzz/mutate.hpp"
#include "../../src/fuzz/random_program.hpp"
#include "../../src/lex/lexer.hpp"
#include "../../src/lex/name_table.hpp"
#include "../../src/parse/recursive_descent.hpp"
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
  fuzz::RandomProgramOptions options;
  options.seed = 2024;
  const std::string first = fuzz::generate_program(options);
  const std::string again = fuzz::generate_program(options);
  CHECK_EQ(first, again);

  options.seed = 2025;
  const std::string other = fuzz::generate_program(options);
  CHECK(first != other);
  CHECK(!first.empty());
}

TEST_CASE("随机生成器：产出的程序语义合法（先声明后使用、实参个数、非零除数）") {
  parse::RecursiveDescentParser parser;
  for (std::uint32_t seed = 1; seed <= 100; ++seed) {
    fuzz::RandomProgramOptions options;
    options.seed = seed;
    const std::string program = fuzz::generate_program(options);
    const CompileResult result = compile_source(program, parser);
    if (count_errors(result) != 0) {
      // 失败时把程序打出来，便于定位是文法理解错了还是生成器写错了。
      CHECK_EQ(std::string("种子 ") + std::to_string(seed) + " 生成了有错的程序：\n" + program,
               std::string("（应当无错）"));
      break;
    }
  }
}

TEST_CASE("随机生成器：默认及遮蔽模式各 300 个程序四引擎全视图一致") {
  const std::string grammar = "--grammar=" + grammar_path();
  CHECK_EQ(fuzz::run_fuzz_command({"check", "--count=300", "--seed=1", grammar}), 0);
  CHECK_EQ(fuzz::run_fuzz_command({"check", "--count=300", "--seed=1", "--shadow", grammar}), 0);

  parse::RecursiveDescentParser rd;
  int shadow_notes = 0;
  for (std::uint32_t seed = 1; seed <= 30; ++seed) {
    const auto result = compile_source(fuzz::generate_program({.seed = seed, .shadow = true}), rd);
    for (const auto& diag : result.diags) {
      if (diag.code == diag_code::kShadowedDeclaration && diag.severity == Severity::Note) {
        ++shadow_notes;
      }
    }
  }
  CHECK(shadow_notes > 0);
}

TEST_CASE("变异器：单词切分规则与严格模式词法器一致") {
  // 只在「词法没报错」的程序上比：负例里的非法字节会被词法器整段跳过（E1001），
  // 本来就不产生单词，那种输入不是变异器要处理的形状。
  std::size_t compared = 0;
  for (const fs::path& path : case_programs()) {
    const std::string source = read_text(path);
    const std::vector<fuzz::WordSpan> words = fuzz::split_words(source);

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
  // 紧邻的运算符、整数和标识符容易在编辑前后被重新切分。
  const std::string source = "program p;var x begin x:=1+2;write(x);x:=x+1 end";
  const auto tokens = [](std::string_view text) {
    std::vector<std::string_view> out;
    for (const auto span : fuzz::split_words(text)) {
      out.push_back(text.substr(span.begin, span.end - span.begin));
    }
    return out;
  };
  using Kind = fuzz::MutationKind;
  for (std::uint32_t seed = 1; seed <= 100; ++seed) {
    for (auto kind : {Kind::Delete, Kind::Replace, Kind::Insert, Kind::Swap}) {
      auto original = tokens(source);
      const auto mutant = fuzz::mutate_once(source, seed, kind);
      const auto actual = tokens(mutant.text);
      CHECK(mutant.kind == kind);
      const auto index = static_cast<std::ptrdiff_t>(mutant.index);
      switch (kind) {
        case Kind::Delete:
          original.erase(original.begin() + index);
          break;
        case Kind::Replace:
          if (actual.size() != original.size()) {
            CHECK_EQ(actual.size(), original.size());
            continue;
          }
          CHECK(original[mutant.index] != actual[mutant.index]);
          original[mutant.index] = actual[mutant.index];
          break;
        case Kind::Insert:
          if (actual.size() != original.size() + 1) {
            CHECK_EQ(actual.size(), original.size() + 1);
            continue;
          }
          original.insert(original.begin() + index, actual[mutant.index]);
          break;
        case Kind::Swap:
          CHECK(original[mutant.index] != original[mutant.index + 1]);
          std::iter_swap(original.begin() + index, original.begin() + index + 1);
          break;
      }
      CHECK(original == actual);
    }
  }
}

TEST_CASE("变异器：确定性、变体互不相同、空输入不崩") {
  const std::string source = read_text(fs::path(repo_root()) / "tests/cases/m0/arithmetic/prog.pl0");
  const std::vector<fuzz::Mutant> first = fuzz::mutate_many(source, 11, 50);
  const std::vector<fuzz::Mutant> second = fuzz::mutate_many(source, 11, 50);
  CHECK_EQ(first.size(), second.size());
  for (std::size_t i = 0; i < first.size() && i < second.size(); ++i) {
    CHECK_EQ(first[i].text, second[i].text);
  }
  CHECK(fuzz::mutate_many("", 1, 5).empty());

  CHECK(fuzz::mutate_once("", 1).text.empty());
}

TEST_CASE("变异器：500 轮全部经过四引擎且无异常") {
  const auto input = fs::path(repo_root()) / "tests/cases/m0/arithmetic/prog.pl0";
  const std::string grammar = "--grammar=" + grammar_path();
  CHECK_EQ(fuzz::run_fuzz_command({"mutate", input.string(), "--rounds=500", "--seed=1", grammar}), 0);
}

TEST_CASE("随机工具：分层依赖与确定性随机实现守护") {
  const auto scan = [](std::string_view directory, const auto& forbidden) {
    std::size_t files = 0;
    for (const auto& entry : fs::directory_iterator(fs::path(repo_root()) / "src" / directory)) {
      const auto ext = entry.path().extension();
      if (ext != ".cpp" && ext != ".hpp") continue;
      ++files;
      const auto source = read_text(entry.path());
      CHECK(!source.empty());
      for (std::string_view term : forbidden) CHECK(source.find(term) == std::string::npos);
    }
    CHECK(files > 0);
  };
  scan("grammar", std::array{"../parse", "../pipeline"});
  scan("fuzz", std::array{"<random>", "mt19937", "uniform_int_distribution",
                          "std::shuffle", "random_device"});
}

TEST_CASE("随机工具：固定种子程序和变体符合逐字节基准") {
  const auto lf = [](std::string text) {
    std::erase(text, '\r');
    return text;
  };
  const auto cases = fs::path(repo_root()) / "tests" / "cases";
  std::string programs;
  for (std::uint32_t seed = 1; seed <= 3; ++seed) {
    if (seed > 1) programs += "\n";
    programs += "// ==== seed " + std::to_string(seed) + " ====\n";
    programs += fuzz::generate_program({.seed = seed});
  }
  CHECK_EQ(programs, lf(read_text(cases / "fuzz/expected-programs-seed1.txt")));

  const auto source = lf(read_text(cases / "m0/arithmetic/prog.pl0"));
  CHECK(!source.empty());
  std::string mutants;
  for (std::uint32_t seed = 1; seed <= 10; ++seed) {
    if (seed > 1) mutants += "\n";
    mutants += "// ==== seed " + std::to_string(seed) + " ====\n";
    mutants += fuzz::mutate_once(source, seed).text;
  }
  CHECK_EQ(mutants, lf(read_text(cases / "fuzz/expected-mutants-seed1.txt")));
}
