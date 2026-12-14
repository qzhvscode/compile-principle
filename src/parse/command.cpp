// src/parse/command.cpp —— `pl0 coverage` 与 `pl0 fix`。

#include "command.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include "../lex/lexer.hpp"
#include "../lex/name_table.hpp"
#include "coverage.hpp"
#include "pl0/diag.hpp"
#include "pl0/parser_engine.hpp"
#include "recursive_descent.hpp"
#include "repair.hpp"

namespace pl0::parse {
namespace {

class Collector final : public DiagSink {
 public:
  void report(Diag diag) override {
    if (diag.severity == Severity::Error || diag.severity == Severity::Fatal) {
      ++errors;
      if (errors == 1) first = std::move(diag);
    }
  }
  int errors = 0;
  Diag first;
};

class LexerStream final : public TokenStream {
 public:
  explicit LexerStream(Lexer& lexer) : lexer_(lexer) {}
  Token next() override { return lexer_.next(); }

 private:
  Lexer& lexer_;
};

bool read_file(const std::string& path, std::string& out) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    std::cerr << "打不开文件 " << path << "\n";
    return false;
  }
  out.assign(std::istreambuf_iterator<char>{input}, {});
  return true;
}

}  // namespace

int run_coverage_command(const std::vector<std::string>& args) {
  bool show_all = false;
  std::vector<std::string> files;
  for (const std::string& arg : args) {
    if (arg == "--all") {
      show_all = true;
    } else if (!arg.empty() && arg[0] == '-') {
      std::cerr << "pl0 coverage：未知参数 " << arg << "（可用 --all）\n";
      return 1;
    } else {
      files.push_back(arg);
    }
  }
  if (files.empty()) {
    std::cerr << "用法：pl0 coverage <文件.pl0>... [--all]\n";
    return 1;
  }

  ProductionCoverage coverage;
  int failed = 0;
  for (const std::string& file : files) {
    std::string source;
    if (!read_file(file, source)) return 1;
    NameTable names;
    Collector diags;
    Lexer lexer(source, names, diags);
    LexerStream stream(lexer);
    RecursiveDescentParser parser;
    // 每个文件单独统计：语法有错的程序只走了半条事件流，不能算进覆盖率。
    ProductionCoverage part;
    parser.parse(stream, part, diags);
    if (diags.errors > 0) {
      ++failed;
      std::cout << "跳过（语法有错，事件流不完整）：" << file << "  第一条错误 " << diags.first.code
                << " 第 " << diags.first.range.begin.line << " 行\n";
      continue;
    }
    coverage.merge(part);
  }

  std::cout << "语料：" << files.size() << " 个文件";
  if (failed > 0) std::cout << "（其中 " << failed << " 个有语法错）";
  std::cout << "\n\n" << coverage.report(show_all);
  return coverage.covered() == coverage.total() ? 0 : 1;
}

int run_fix_command(const std::vector<std::string>& args) {
  std::string path;
  RepairOptions options;
  for (const std::string& arg : args) {
    if (arg.rfind("--limit=", 0) == 0) {
      options.limit = static_cast<std::size_t>(std::stoul(arg.substr(8)));
    } else if (arg.rfind("--window=", 0) == 0) {
      options.window = static_cast<std::size_t>(std::stoul(arg.substr(9)));
    } else if (arg.rfind("--max-cost=", 0) == 0) {
      options.max_cost = std::stoi(arg.substr(11));
    } else if (!arg.empty() && arg[0] == '-') {
      std::cerr << "pl0 fix：未知参数 " << arg << "（可用 --limit= --window= --max-cost=）\n";
      return 1;
    } else {
      path = arg;
    }
  }
  if (path.empty()) {
    std::cerr << "用法：pl0 fix <文件.pl0> [--limit=3] [--window=3] [--max-cost=2]\n";
    return 1;
  }

  std::string source;
  if (!read_file(path, source)) return 1;

  const SyntaxCheck check = syntax_check(source);
  std::cout << "文件：" << path << "\n";
  if (check.errors == 0) {
    std::cout << "语法无错，不需要修复。\n";
    return 0;
  }
  std::cout << "错误：E" << check.code << "  第 " << 1 << " 处起，" << check.errors << " 个错误；"
            << "第一条：" << check.message << "\n\n";

  const auto suggestions = suggest_repairs(source, options);
  if (suggestions.empty()) {
    std::cout << "没有找到「一改就好」的方案 —— 错误可能不在单个单词上"
                 "（例如整段结构缺失）。试试 --max-cost=3 或 --window=6。\n";
    return 1;
  }

  std::cout << "修复建议（按「剩余错误 → 代价 → 改完能走多远」排序）：\n";
  std::size_t rank = 0;
  for (const RepairSuggestion& suggestion : suggestions) {
    ++rank;
    std::cout << "  " << rank << ") 代价 " << suggestion.cost << "，剩余 "
              << suggestion.remaining_errors << " 个错误，改完能读到第 "
              << suggestion.tokens_advanced << " 个单词\n";
    for (const RepairEdit& edit : suggestion.edits) {
      std::cout << "     第 " << edit.line << " 行第 " << edit.col << " 列：" << edit.description
                << "\n";
    }
    std::cout << "     ── 改完的源码（" << suggestion.source.size() << " 字节）\n";
  }
  std::cout << "\n提示：pl0 fix 只做词法/语法层的修复；改完请再跑 pl0 dump 看语义诊断。\n";
  return 0;
}

}  // namespace pl0::parse
