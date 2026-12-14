// src/grammar/ll1.cpp —— LL(1) 预测分析表与冲突报告的实现。

#include "ll1.hpp"

#include <algorithm>
#include <map>
#include <sstream>

namespace pl0::grammar {

bool LL1Table::build(const Grammar& grammar, LL1Table& out) {
  out.nonterminals_ = grammar.nonterminals();
  out.terminals_ = grammar.terminals();

  // 表格按「终结符在 terminals_ 里的下标」索引。
  std::map<TokenKind, int> column;
  for (std::size_t i = 0; i < out.terminals_.size(); ++i) {
    column[out.terminals_[i]] = static_cast<int>(i);
  }

  out.table_.assign(out.nonterminals_.size(),
                     TableRow(out.terminals_.size(), -1));

  for (const Production& production : grammar.productions()) {
    const TerminalSet select = grammar.select(production);
    const auto row = out.nonterminals_.size() ? production.lhs - 1 : 0;
    const bool empty_production = production.rhs.empty();

    for (TokenKind lookahead : select.list()) {
      const auto it = column.find(lookahead);
      if (it == column.end()) continue;
      int& cell = out.table_[row][static_cast<std::size_t>(it->second)];
      if (cell < 0) {
        cell = static_cast<int>(production.index);
        continue;
      }

      // 同一格子上已有候选 —— 这就是冲突。
      const Production& previous = grammar.productions()[static_cast<std::size_t>(cell)];
      Conflict conflict;
      conflict.nonterm = production.lhs;
      conflict.nontermName = production.lhsName;
      conflict.lookahead = lookahead;
      conflict.first = cell;
      conflict.second = static_cast<int>(production.index);
      const bool previous_empty = previous.rhs.empty();
      if (previous_empty != empty_production) {
        conflict.kind = Conflict::Kind::ShiftReduce;
        conflict.detail = "同一个前瞻符上既要移进 '" + std::string(token_kind_name(lookahead)) +
                          "'，又要按空产生式归约";
      } else {
        conflict.kind = Conflict::Kind::ReduceReduce;
        conflict.detail = "同一个前瞻符上有两个候选式，归约产生歧义";
      }
      out.conflicts_.push_back(std::move(conflict));
    }
  }
  return true;
}

int LL1Table::entry(std::uint16_t nonterm, TokenKind lookahead) const {
  if (nonterm == 0 || nonterm > nonterminals_.size()) return -1;
  const auto it = std::find(terminals_.begin(), terminals_.end(), lookahead);
  if (it == terminals_.end()) return -1;
  const auto column = static_cast<std::size_t>(it - terminals_.begin());
  return table_[nonterm - 1][column];
}

std::string LL1Table::to_string() const {
  std::ostringstream out;
  out << "LL(1) 预测分析表\n";
  for (std::size_t row = 0; row < nonterminals_.size(); ++row) {
    out << nonterminals_[row] << " :";
    bool any = false;
    for (std::size_t column = 0; column < terminals_.size(); ++column) {
      if (table_[row][column] < 0) continue;
      if (!any) out << ' ';
      any = true;
      out << token_kind_name(terminals_[column]) << ' ';
    }
    if (!any) out << " （无）";
    out << '\n';
  }
  return out.str();
}

}  // namespace pl0::grammar
