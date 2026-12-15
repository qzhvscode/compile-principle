// src/grammar/command.cpp —— `pl0 grammar` 子命令的实现。
//
// 输出面向两处用途：报告里的表格，以及答辩时现场演示。
// 所以每张表都带表头，集合用 {a, b, c} 的紧凑写法。

#include "command.hpp"

#include <cstdio>
#include <filesystem>
#include <iostream>
#include <sstream>

#include "grammar.hpp"
#include "ll1.hpp"
#include "railroad.hpp"
#include "syntax_error.hpp"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace pl0::grammar {
namespace {

void print_grammar_help(std::ostream& out) {
  out << "用法：pl0 grammar [选项]\n"
      << "  （无选项）             打印文法规模摘要与 LL(1) 冲突列表\n"
      << "  --first                打印各非终结符的 FIRST 集\n"
      << "  --follow               打印各非终结符的 FOLLOW 集\n"
      << "  --select               打印各产生式的 SELECT 集\n"
      << "  --ll1                  打印 LL(1) 预测分析表与冲突详情\n"
      << "  --railroad [-o <目录>] 生成 EBNF 铁路图（SVG）；指定 -o 时为全部非终结符输出独立\n"
      << "                         <非终结符>.svg、overview.svg 与 index.md，不指定 -o 时向标准\n"
      << "                         输出写出核心构型总览 SVG\n"
      << "  --grammar=<路径>       指定外部文法文件（默认使用内嵌严格 PL/0 文法）\n"
      << "  -h, --help             显示本帮助信息\n";
}

std::string production_text(const Production& production) {
  std::ostringstream out;
  out << production.lhsName << " ->";
  if (production.rhs.empty()) {
    out << " ε";
  } else {
    for (const Symbol& symbol : production.rhs) {
      out << ' ';
      switch (symbol.kind) {
        case Symbol::Kind::Terminal: out << '\'' << symbol.text << '\''; break;
        case Symbol::Kind::Nonterminal: out << symbol.text; break;
        case Symbol::Kind::Action: out << '@' << symbol.text; break;
      }
    }
  }
  return out.str();
}

}  // namespace

int run_grammar_command(const std::vector<std::string>& args) {
  bool want_first = false;
  bool want_follow = false;
  bool want_select = false;
  bool want_ll1 = false;
  bool want_railroad = false;
  std::string grammar_path;
  std::string out_dir;

  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& arg = args[i];
    if (arg == "-h" || arg == "--help") {
      print_grammar_help(std::cout);
      return 0;
    } else if (arg == "--first") {
      want_first = true;
    } else if (arg == "--follow") {
      want_follow = true;
    } else if (arg == "--select") {
      want_select = true;
    } else if (arg == "--ll1") {
      want_ll1 = true;
    } else if (arg == "--railroad") {
      want_railroad = true;
    } else if (arg == "-o" || arg == "--out") {
      if (i + 1 >= args.size()) {
        std::cerr << "pl0 grammar：" << arg << " 缺少目录参数\n";
        return 1;
      }
      out_dir = args[++i];
    } else if (arg.rfind("--out=", 0) == 0) {
      out_dir = arg.substr(6);
    } else if (arg.rfind("--grammar=", 0) == 0) {
      grammar_path = arg.substr(10);
    } else if (arg == "--slr") {
      std::cerr << "pl0 grammar " << arg << "：尚未实现。\n";
      return 2;
    } else {
      std::cerr << "pl0 grammar：未知参数 " << arg << "\n";
      return 1;
    }
  }

  if (!out_dir.empty() && !want_railroad) {
    std::cerr << "pl0 grammar：-o/--out 仅配合 --railroad 使用\n";
    return 1;
  }

  const bool any = want_first || want_follow || want_select || want_ll1 || want_railroad;

  Grammar custom_grammar;
  const Grammar* grammar_ptr = nullptr;
  if (grammar_path.empty()) {
    grammar_ptr = &strict_grammar();
  } else {
    std::string error;
    if (!Grammar::load(grammar_path, custom_grammar, error)) {
      std::cerr << error << "\n";
      return 1;
    }
    grammar_ptr = &custom_grammar;
  }
  const Grammar& grammar = *grammar_ptr;

  if (want_railroad && !want_first && !want_follow && !want_select && !want_ll1) {
    const RailroadCollection collection = build_railroad_collection(grammar);
    if (out_dir.empty()) {
#ifdef _WIN32
      _setmode(_fileno(stdout), _O_BINARY);
#endif
      std::cout.write(collection.overview_svg.data(),
                      static_cast<std::streamsize>(collection.overview_svg.size()));
      return std::cout ? 0 : 1;
    }
    std::string write_err;
    if (!write_railroad_directory(collection, std::filesystem::path(out_dir), write_err)) {
      std::cerr << "pl0 grammar --railroad：" << write_err << "\n";
      return 1;
    }
    std::cout << "已生成 " << collection.diagrams.size()
              << " 张语法图及 overview.svg / index.md 至 " << out_dir << "\n";
    return 0;
  }

  LL1Table table;
  LL1Table::build(grammar, table);

  if (!any) {
    std::cout << "文法文件：" << (grammar_path.empty() ? "内嵌 PL/0 文法" : grammar_path) << "\n"
              << "非终结符：" << grammar.nonterminals().size() << " 个\n"
              << "产生式  ：" << grammar.productions().size() << " 条\n"
              << "动作符号：" << grammar.actions().size() << " 个\n"
              << "终结符  ：" << grammar.terminals().size() << " 个\n"
              << "LL(1) 冲突：" << table.conflicts().size() << " 个\n";
    for (const Conflict& conflict : table.conflicts()) {
      std::cout << "  · " << conflict.nontermName << " 在前瞻符 "
                << token_kind_name(conflict.lookahead) << " 上"
                << (conflict.kind == Conflict::Kind::ShiftReduce ? "移进-归约冲突" : "归约-归约冲突")
                << "：" << conflict.detail << "\n";
    }
    return 0;
  }

  if (want_first) {
    std::cout << "=== FIRST 集 ===\n";
    for (std::size_t i = 0; i < grammar.nonterminals().size(); ++i) {
      const auto id = static_cast<std::uint16_t>(i + 1);
      std::cout << "FIRST(" << grammar.nonterminals()[i] << ") = " << grammar.first(id).to_string()
                << "\n";
    }
  }

  if (want_follow) {
    std::cout << "\n=== FOLLOW 集 ===\n";
    for (std::size_t i = 0; i < grammar.nonterminals().size(); ++i) {
      const auto id = static_cast<std::uint16_t>(i + 1);
      std::cout << "FOLLOW(" << grammar.nonterminals()[i] << ") = " << grammar.follow(id).to_string()
                << "\n";
    }
  }

  if (want_select) {
    std::cout << "\n=== SELECT 集 ===\n";
    for (const Production& production : grammar.productions()) {
      std::cout << "SELECT(" << production_text(production) << ") = "
                << grammar.select(production).to_string() << "\n";
    }
  }

  if (want_ll1) {
    std::cout << "\n=== LL(1) 预测分析表 ===\n";
    std::cout << table.to_string();
    std::cout << "\n冲突 " << table.conflicts().size() << " 个：\n";
    for (const Conflict& conflict : table.conflicts()) {
      std::cout << "  · " << conflict.nontermName << " 在前瞻符 "
                << token_kind_name(conflict.lookahead) << " 上"
                << (conflict.kind == Conflict::Kind::ShiftReduce ? "移进-归约冲突" : "归约-归约冲突")
                << "\n    " << conflict.detail << "\n";
      const Production& first = grammar.productions()[static_cast<std::size_t>(conflict.first)];
      const Production& second = grammar.productions()[static_cast<std::size_t>(conflict.second)];
      std::cout << "    候选一：" << production_text(first) << "\n";
      std::cout << "    候选二：" << production_text(second) << "\n";
    }
  }

  if (want_railroad) {
    const RailroadCollection collection = build_railroad_collection(grammar);
    if (out_dir.empty()) {
      std::cout << "\n=== 铁路图总览 SVG ===\n" << collection.overview_svg;
    } else {
      std::string write_err;
      if (!write_railroad_directory(collection, std::filesystem::path(out_dir), write_err)) {
        std::cerr << "pl0 grammar --railroad：" << write_err << "\n";
        return 1;
      }
      std::cout << "\n已生成 " << collection.diagrams.size()
                << " 张语法图及 overview.svg / index.md 至 " << out_dir << "\n";
    }
  }

  return 0;
}

}  // namespace pl0::grammar
