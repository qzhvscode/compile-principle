#pragma once

// src/parse/slr_parser.hpp —— SLR(1) 分析器（引擎③，自底向上）。
//
// 【与引擎①②的区别】
//   引擎①（递归下降）与引擎②（表驱动 LL(1)）都是自顶向下：进入非终结符时发
//   Enter，离开时发 Exit，顺序天然自上而下。引擎③是**自底向上**的 LR 分析器：
//   先归约最内层的产生式，再归约外层，事件顺序是反的。
//
//   所以引擎③在归约时把事件**攒进子树**（TreeNode），整棵树归约完成后，
//   再按规范先序重放成事件流（tree.hpp）。四个引擎的事件流因此可以逐条 diff
//   （独创点①）—— 这就是「事件流是语法树的函数」的第三份独立实现。
//
// 【SLR(1) 表怎么来】
//   LR(0) 项目集规范族 + FOLLOW 集提供归约前瞻，见 src/parse/slr_parser.cpp 的
//   建表部分（课件第 4 章 LR 分析）。悬空 else 在表上表现为移进-归约冲突，
//   按「移进优先」消解，与引擎①②一致（else 归最近的 if）。

#include <memory>
#include <string>
#include <vector>

#include "../grammar/grammar.hpp"
#include "pl0/parser_engine.hpp"
#include "pl0/token.hpp"

namespace pl0::parse {

class SLRParser final : public ParserEngine {
 public:
  /// @param scanned 若非空，分析时把扫描到的单词收集进这里（供 --view=tokens 视图）。
  /// @param grammarPath 文法文件路径（默认 grammar/pl0.grammar）。
  explicit SLRParser(std::vector<Token>* scanned = nullptr,
                     std::string grammarPath = "grammar/pl0.grammar");
  ~SLRParser() override;

  void parse(TokenStream& stream, EventSink& sink, DiagSink& diags) override;

  /// 文法与表是否装载成功。失败时 error() 里有原因。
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
