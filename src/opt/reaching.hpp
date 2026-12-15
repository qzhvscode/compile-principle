/*
 * 程序名：reaching.hpp
 * 所属模块：代码优化（C 负责）
 * 功能：到达定值分析（正向数据流）。代码外提判断“不变运算”和三个条件都要用它。
 * 主要内容：常量 kEntryDef；类型 DefFacts；结构体 ReachingDefs；函数 reaching_definitions、may_define
 * 作者：刘通良（C）    日期：2026-12-14
 */
#pragma once

#include <set>
#include <string>
#include <utility>
#include <vector>

#include "cfg.hpp"
#include "pl0/quad.hpp"
#include "quad_util.hpp"

namespace pl0::opt {

// 过程入口处的“定值”：变量进入本过程时本来就有的值（形参的实参值、外层变量的值、局部量的 0）。
// 用一个不可能是四元式下标的数表示
const std::size_t kEntryDef = (std::size_t)-1;

// 一个定值写成 (单元, 定值点)，定值点是四元式下标或 kEntryDef
typedef std::set<std::pair<Var, std::size_t>> DefFacts;

// 第 i 条四元式会不会给 v 定值：
//   运算、赋值的结果，read 的目标，是确定的定值；
//   call 可能改任何变量（临时量除外），也算对每个变量的一次定值，但不注销它们以前的定值
bool may_define(const Module& m, const Function& f, std::size_t i, const Var& v);

struct ReachingDefs {
  std::vector<DefFacts> in;      // 每个基本块入口处的到达定值
  std::vector<DefFacts> out;     // 每个基本块出口处的到达定值
  std::vector<DefFacts> before;  // 每条四元式执行之前的到达定值（不在块里的为空）

  // 到达第 i 条之前、给 v 定值的所有定值点，从小到大（kEntryDef 最大，排最后）
  std::vector<std::size_t> defs_of(std::size_t i, const Var& v) const;
};

// 求到达定值
ReachingDefs reaching_definitions(const Module& m, const Function& f, const FlowGraph& g);

// 写成 "{x@3, x@入口, t0@5}" 的样子
std::string dump_facts(const Module& m, const DefFacts& facts);

}  // namespace pl0::opt
