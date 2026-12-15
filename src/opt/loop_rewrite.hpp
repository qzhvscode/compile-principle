/*
 * 程序名：loop_rewrite.hpp
 * 所属模块：代码优化（C 负责）
 * 功能：代码外提（licm.cpp）和强度削弱、删除归纳变量（ivopt.cpp）共用的东西：
 *       一个过程的各种分析结果放在一起；在循环入口前插入前置结点；删除、插入四元式后重新对上跳转。
 * 主要内容：结构体 LoopAnalysis；函数 preheader_obstacle、rewrite_loop、first_free_temp
 * 作者：刘通良（C）    日期：2026-12-14
 */
#pragma once

#include <string>
#include <vector>

#include "cfg.hpp"
#include "liveness.hpp"
#include "loops.hpp"
#include "pl0/quad.hpp"
#include "reaching.hpp"

namespace pl0::opt {

// 一个过程的程序流图、必经结点、到达定值、活跃变量，以及每条四元式的引用、定值
struct LoopAnalysis {
  FlowGraph g;
  Dominators dom;
  ReachingDefs rd;
  Liveness lv;
  std::vector<UseDef> ud;

  LoopAnalysis(const Module& m, const Function& f);

  // 第 i 条四元式在不在循环 loop 里（不可到达的四元式不在任何循环里）
  bool in_loop(const Loop& loop, std::size_t i) const;
  // 循环里全部四元式的下标，从小到大
  std::vector<std::size_t> loop_quads(const Loop& loop) const;
  // 入口结点第一条四元式的下标
  std::size_t header_quad(const Loop& loop) const;
  // v 离开循环以后是不是还活跃：看每条走出循环的边，它的目标块入口处 v 活不活跃
  bool live_after(const Loop& loop, const Var& v) const;
};

// 能不能在循环入口前面放前置结点。不能时返回 true，原因放在 reason 里
bool preheader_obstacle(const Function& f, const LoopAnalysis& a, const Loop& loop,
                        std::string& reason);

// 改写循环（详细说明见 loop_rewrite.cpp）
void rewrite_loop(Function& f, std::size_t h, const std::vector<Quad>& pre,
                  const std::vector<bool>& in_loop, const std::vector<bool>& removed,
                  const std::vector<std::vector<Quad>>& after);

// 本过程还没用过的最小临时量编号
long long first_free_temp(const Function& f);

// 写成 "B3" 的样子
std::string block_name(std::size_t b);

}  // namespace pl0::opt
