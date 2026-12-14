#pragma once

// src/grammar/opg.hpp —— 算符优先（OPG）分析表：FIRSTVT / LASTVT 与优先关系。
//
// 【为什么不用严格文法直接算】
//   grammar/pl0.grammar 是消除左递归后的严格文法，运算符被封装成非终结符
//   （AddOp -> '+' | '-'，MulOp -> '*' | '/'）。算符优先文法要求的是**左递归**
//   形式，运算符直接出现在产生式右部。所以本模块内置一份「表达式子文法」
//   （左递归，等价于严格文法的 Exp/Term/Factor 部分），据此计算 FIRSTVT/LASTVT
//   和优先关系表。这就是 contracts.md §5.9 说的「OPG 的表达式和条件必须映射回
//   严格文法」——算符优先在左递归子文法上算，归约时再映射回严格文法层次。
//
// 【表达式子文法（左递归）】
//     E -> E + T | E - T | T
//     T -> T * F | T / F | F
//     F -> ( E ) | IDENT | INTEGER
//   一元 +/- 不在子文法里：严格文法把它放在 SignOpt（表达式最前），与二元
//   AddOp 分开。若写成 F -> - F，一元与二元共用同一个 TokenKind，优先关系表
//   就无法区分（+ ⋖ * 与 * ⋖ + 会打架）。
//   这是经典教材的算符优先例子。FIRSTVT/LASTVT 与优先关系表都由它算出，
//   运算符的优先级天然体现在表里（* / 高于 + -，括号最高/最低）。
//
// 【优先关系语义（课件第 5 章）】
//     a ⋖ b   a 优先级低于 b：读入 b 时先「移进」（b 要先算）
//     a ≐ b   a、b 同级相邻（如括号配对）
//     a ⋗ b   a 优先级高于 b：先「归约」栈顶以 a 结尾的短语

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "pl0/token.hpp"

namespace pl0::grammar {

/// 终结符之间的三种优先关系。
enum class OpgRelation : std::uint8_t {
  None = 0,    ///< 无关系（这两个终结符不会相邻）
  Less = 1,    ///< a ⋖ b
  Equal = 2,   ///< a ≐ b
  Greater = 3  ///< a ⋗ b
};

/// 算符优先关系表（针对表达式子文法）。
class OpgTable {
 public:
  /// 由表达式子文法计算 FIRSTVT/LASTVT 与优先关系表。
  static OpgTable build();

  /// FIRSTVT(非终结符 E/T/F)。键：0=E、1=T、2=F。
  const std::map<int, std::vector<TokenKind>>& firstvt() const { return firstvt_; }
  /// LASTVT(非终结符 E/T/F)。
  const std::map<int, std::vector<TokenKind>>& lastvt() const { return lastvt_; }

  /// 查询 a 与 b 的优先关系。
  OpgRelation relation(TokenKind a, TokenKind b) const;

  /// 报告用：把所有非 None 的关系列成 "a ⋖ b" 之类的字符串。
  std::string to_string() const;

 private:
  std::map<int, std::vector<TokenKind>> firstvt_;
  std::map<int, std::vector<TokenKind>> lastvt_;
  std::vector<std::vector<OpgRelation>> table_;
};

}  // namespace pl0::grammar
