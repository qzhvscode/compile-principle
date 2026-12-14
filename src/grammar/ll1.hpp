#pragma once

// src/grammar/ll1.hpp —— LL(1) 预测分析表与冲突报告。
//
// 【表怎么来的】
//   M[A][a] = 选出 A 的候选式，它的 SELECT 集合里含有 a。
//   SELECT(A → α) = FIRST(α) ∪（α 可空时加 FOLLOW(A)）。
//   一个格子出现两个候选就是冲突：
//     * 一个候选可空（归约）、另一个不空（移进）→ 移进-归约冲突；
//     * 两个候选都可空 → 归约-归约冲突。
//
// 【本文法应当只报一个冲突】
//   悬空 else：ElseOpt → 'else' Statement | ε。
//   SELECT('else' Statement) = {else}，SELECT(ε) = FOLLOW(ElseOpt) ⊇ {else}，
//   两者在 M[ElseOpt][else] 上相遇。教材里的老规矩是「else 归最近的 if」，
//   实现上靠「优先移进」消解，所以这里只报告、不改表。

#include <string>
#include <vector>

#include "grammar.hpp"

namespace pl0::grammar {

/// 表里的一格：产生式下标；-1 表示该格不可用（出错）。
using TableRow = std::vector<int>;

struct Conflict {
  enum class Kind : std::uint8_t { ShiftReduce, ReduceReduce };

  Kind kind = Kind::ShiftReduce;
  std::uint16_t nonterm = 0;   ///< 冲突所在的非终结符
  std::string nontermName;
  TokenKind lookahead = TokenKind::Eof;
  int first = -1;              ///< 第一个候选（先填进去的）
  int second = -1;             ///< 与之冲突的候选
  std::string detail;          ///< 一句话说明
};

class LL1Table {
 public:
  /// 按 SELECT 集建表。冲突记进 conflicts()，不阻止建表。
  static bool build(const Grammar& grammar, LL1Table& out);

  /// table()[非终结符下标][终结符下标]
  const std::vector<TableRow>& table() const { return table_; }
  const std::vector<Conflict>& conflicts() const { return conflicts_; }
  const std::vector<std::string>& nonterminals() const { return nonterminals_; }
  const std::vector<TokenKind>& terminals() const { return terminals_; }

  /// 某个格子上选中的产生式下标，-1 表示不可用。
  int entry(std::uint16_t nonterm, TokenKind lookahead) const;

  /// 表的文本转储（报告用）：每行一个非终结符，列出它能开头的终结符。
  std::string to_string() const;

 private:
  std::vector<TableRow> table_;
  std::vector<std::string> nonterminals_;
  std::vector<TokenKind> terminals_;
  std::vector<Conflict> conflicts_;
};

}  // namespace pl0::grammar
