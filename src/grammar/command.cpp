// src/grammar/command.cpp —— `pl0 grammar` 子命令的实现。
//
// 输出面向两处用途：报告里的表格，以及答辩时现场演示。
// 所以每张表都带表头，集合用 {a, b, c} 的紧凑写法。

#include "command.hpp"

#include <filesystem>
#include <iostream>
#include <sstream>

#include "grammar.hpp"
#include "ll1.hpp"

namespace pl0::grammar {
namespace {

/// 找文法文件：先看命令行给的，再看仓库里的默认位置。
std::string resolve_grammar_path(const std::string& given) {
  if (!given.empty()) return given;
  // 从可执行文件所在位置往上找仓库根（build/<preset>/bin/pl0.exe → 仓库根）。
  std::error_code error;
  auto directory = std::filesystem::current_path(error);
  if (error) return "grammar/pl0.grammar";
  for (int i = 0; i < 6; ++i) {
    const auto candidate = directory / "grammar" / "pl0.grammar";
    if (std::filesystem::exists(candidate, error)) return candidate.string();
    if (!directory.has_parent_path()) break;
    directory = directory.parent_path();
  }
  return "grammar/pl0.grammar";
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
  std::string grammar_path;

  for (const std::string& arg : args) {
    if (arg == "--first") {
      want_first = true;
    } else if (arg == "--follow") {
      want_follow = true;
    } else if (arg == "--select") {
      want_select = true;
    } else if (arg == "--ll1") {
      want_ll1 = true;
    } else if (arg.rfind("--grammar=", 0) == 0) {
      grammar_path = arg.substr(10);
    } else if (arg == "--slr" || arg == "--railroad") {
      std::cerr << "pl0 grammar " << arg << "：尚未实现。\n";
      return 2;
    } else {
      std::cerr << "pl0 grammar：未知参数 " << arg << "\n";
      return 1;
    }
  }
  const bool any = want_first || want_follow || want_select || want_ll1;

  const std::string path = resolve_grammar_path(grammar_path);
  Grammar grammar;
  std::string error;
  if (!Grammar::load(path, grammar, error)) {
    std::cerr << error << "\n";
    return 1;
  }

  LL1Table table;
  LL1Table::build(grammar, table);

  if (!any) {
    std::cout << "文法文件：" << path << "\n"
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

  return 0;
}

}  // namespace pl0::grammar
