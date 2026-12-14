#pragma once

// src/parse/opg_parser.hpp —— 算符优先分析器（引擎④）。
//
// 【定位（实现方案 §5.2）】
//   引擎④是「表达式子分析器」：语句、块、声明等非表达式部分复用引擎①的
//   递归下降结构；只有表达式（Exp/Term/Factor 及 AddTail/MulTail）用**算符
//   优先**算法处理。表达式运算符的优先级由 src/grammar/opg.hpp 的
//   FIRSTVT/LASTVT 算出的优先关系表驱动，而不是手写「先乘除后加减」。
//
// 【与引擎①②③的区别】
//   ①②自顶向下、③是 SLR 自底向上；④是**算符优先**自底向上。算符优先
//   只关心终结符（运算符）之间的优先级，用「移进-归约」处理运算数栈与
//   运算符栈。它与 SLR 一样先建树、再按规范先序重放事件流（tree.hpp），
//   所以四份实现的事件流可以逐条 diff（独创点①）。
//
// 【映射回严格文法（contracts.md §5.9）】
//   算符优先在左递归子文法（E -> E+T | T，T -> T*F | F，F -> (E) | IDENT
//   | INTEGER）上归约，归约结果要映射回严格文法的右递归层次：
//     x + y → Exp{SignOpt(ε), Term(x), @apply_sign, AddTail{AddOp(+),
//              Term(y), @additive, AddTail(ε)}}
//     x * y → Term{Factor(x), MulTail{MulOp(*), Factor(y), @multiplicative,
//              MulTail(ε)}}
//   一元 +/- 在 SignOpt 里处理，与二元 AddOp 分离（严格文法的消歧技巧）。

#include <memory>
#include <string>
#include <vector>

#include "../grammar/grammar.hpp"
#include "pl0/parser_engine.hpp"
#include "pl0/token.hpp"

namespace pl0::parse {

class OPGParser final : public ParserEngine {
 public:
  /// @param scanned 若非空，分析时把扫描到的单词收集进这里（供 --view=tokens 视图）。
  /// @param grammarPath 文法文件路径（默认 grammar/pl0.grammar）。
  explicit OPGParser(std::vector<Token>* scanned = nullptr,
                     std::string grammarPath = "grammar/pl0.grammar");
  ~OPGParser() override;

  void parse(TokenStream& stream, EventSink& sink, DiagSink& diags) override;

  bool ready() const { return ready_; }
  const std::string& error() const { return error_; }

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::string grammar_path_;
  bool ready_ = false;
  std::string error_;
  grammar::Grammar grammar_;
  std::vector<Token>* scanned_ = nullptr;
};

}  // namespace pl0::parse
