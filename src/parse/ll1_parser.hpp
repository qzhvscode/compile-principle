#pragma once

// src/parse/ll1_parser.hpp —— 表驱动 LL(1) 分析器（引擎②）。
//
// 【与引擎①的区别】
//   引擎①（递归下降）按文法手写一个函数一个非终结符；引擎②用 FIRST/SELECT
//   算出的预测分析表决定每个非终结符选哪个候选式，用**统一的显式栈**推进。
//   两份实现互相独立，所以它们的事件流相同才能说明「事件流是语法树的函数」。
//
// 【事件怎么来的】
//   自顶向下，边分析边发事件（Enter / Token / Action / Exit），与引擎①同构。
//   区别只在「候选式选择」：引擎①手写 if 判断，引擎②查预测表。
//   （「建树 → 规范先序重放」留给自底向上的引擎③ SLR(1) 与引擎④ 算符优先，
//   见 tree.hpp —— 它们必须先看到整棵树才知道结构。）

#include <string>
#include <vector>

#include "../grammar/grammar.hpp"
#include "../grammar/ll1.hpp"
#include "pl0/parser_engine.hpp"
#include "pl0/token.hpp"

namespace pl0::parse {

class LL1Parser final : public ParserEngine {
 public:
  /// @param scanned 若非空，分析时把扫描到的单词收集进这里（供 --view=tokens 视图）。
  /// @param grammarPath 文法文件路径（默认 grammar/pl0.grammar）。
  explicit LL1Parser(std::vector<Token>* scanned = nullptr,
                     std::string grammarPath = "grammar/pl0.grammar");

  void parse(TokenStream& stream, EventSink& sink, DiagSink& diags) override;

  /// 文法与表是否装载成功。失败时 error() 里有原因。
  bool ready() const { return ready_; }
  const std::string& error() const { return error_; }

 private:
  std::string grammar_path_;
  bool ready_ = false;
  std::string error_;
  grammar::Grammar grammar_;
  grammar::LL1Table table_;
  std::vector<Token>* scanned_ = nullptr;
};

}  // namespace pl0::parse
