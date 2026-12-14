#pragma once

// src/parse/repair.hpp —— 代价最小错误修复（独创点⑩）。
//
// 【问题】语法分析器报「期待 ;，读到 write」时，学生真正想知道的是：
//   我该在哪、加/删/改哪个词，改完就能过？
//
// 【做法】在错误处附近做**单词级**的有界搜索：
//     插入一个终结符 / 删除一个单词 / 把一个单词换成另一个终结符
//   每个候选都**真的重新分析一遍**改过的源程序，用分析器自己的结论打分 ——
//   不查表猜「LL(1) 表里缺什么」，因为只有分析器说了算。
//
// 【打分】排序键依次是
//     1. 剩余错误数（越少越好，0 = 修好了）
//     2. 编辑代价（插入 1 / 替换 2 / 删除 3：删掉用户写的东西最不可逆）
//     3. 修好之后能走多远（推进到的单词数，越大越好）
//   一步改不好就再叠加一步（有界，最多 max_cost），所以能给出「两处都改」的方案。
//
// 【为什么不用 gcc/clang 的「did you mean」】
//   那需要编辑距离对着符号表猜；这里要的是「最小代价让文法接受」，
//   并且每一步都能在报告里解释清楚（代价、剩余错误、推进距离）。

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "pl0/diag.hpp"

namespace pl0::parse {

/// 一次单词级编辑。
struct RepairEdit {
  enum class Kind : std::uint8_t { Insert, Delete, Replace };

  Kind kind = Kind::Insert;
  std::uint32_t begin = 0;  ///< 源码字节偏移（区间 [begin, end)）
  std::uint32_t end = 0;
  std::string text;                 ///< Insert/Replace 的新文本（已带空格保护）
  std::string description;          ///< 中文说明，如「插入 ';'」
  std::uint32_t line = 1;           ///< 编辑位置的行列（1 起）
  std::uint32_t col = 1;
};

/// 一条修复建议。
struct RepairSuggestion {
  int cost = 0;                    ///< 编辑代价合计
  int remaining_errors = 0;        ///< 修完还剩几个错误
  std::size_t tokens_advanced = 0; ///< 修完能读到第几个单词
  std::vector<RepairEdit> edits;   ///< 按源码顺序
  std::string source;              ///< 改完的完整源码
  std::string summary;             ///< 中文一句话
};

struct RepairOptions {
  std::size_t limit = 3;    ///< 最多返回几条建议
  std::size_t window = 3;   ///< 在错误词前后各看几个单词
  int max_cost = 2;         ///< 允许叠加的编辑代价上限
};

/// 分析结果摘要（打分用）。
struct SyntaxCheck {
  int errors = 0;                 ///< 错误（词法 + 语法）条数
  std::uint32_t first_error = 0;  ///< 第一条错误的字节偏移
  std::size_t tokens = 0;         ///< 第一条错误之前已经读过的单词数
  pl0::DiagCode code = 0;         ///< 第一条错误的编号
  std::string message;            ///< 第一条错误的中文说明
};

/// 只跑词法 + 语法（递归下降引擎），不进语义层。
SyntaxCheck syntax_check(std::string_view source);

/// 给出修复建议，已按打分键排序。源程序本身没有错误时返回空。
std::vector<RepairSuggestion> suggest_repairs(std::string_view source,
                                              const RepairOptions& options = {});

}  // namespace pl0::parse
