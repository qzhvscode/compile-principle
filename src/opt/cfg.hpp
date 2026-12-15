/*
 * 程序名：cfg.hpp
 * 所属模块：代码优化（C 负责）
 * 功能：划分基本块、构造程序流图（课件第 10 章 10.2.1）。
 * 主要内容：结构体 BasicBlock、FlowGraph；函数 jump_target、find_leaders、build_flow_graph、
 *           reachable_blocks
 * 作者：刘通良（C）    日期：2026-12-14
 */
#pragma once

#include <string>
#include <vector>

#include "pl0/quad.hpp"
#include "quad_util.hpp"

namespace pl0::opt {

// 不在任何基本块里（不可到达）的四元式，block_of 记成这个值
const std::size_t kNoBlock = (std::size_t)-1;

// 跳转四元式在本函数里跳到第几条，存到 target 里。不是跳转或者目标不对时返回 false
bool jump_target(const Function& f, const Quad& q, std::size_t& target);

struct BasicBlock {
  std::size_t begin = 0;          // 入口语句的下标
  std::size_t end = 0;            // 最后一条语句的下一个位置
  std::vector<std::size_t> succ;  // 后继块
  std::vector<std::size_t> pred;  // 前驱块
};

struct FlowGraph {
  std::vector<BasicBlock> blocks;     // blocks[0] 是首结点
  std::vector<std::size_t> block_of;  // 每条四元式在哪个块里，不在任何块里的是 kNoBlock
};

// 第（1）步，找入口语句：①程序的第一句；②跳转能到的语句；③条件跳转的下一句。从小到大返回
std::vector<std::size_t> find_leaders(const Function& f);

// 第（2）（3）步，划分基本块并连边
FlowGraph build_flow_graph(const Function& f);

// 从首结点出发，沿着边能走到哪些块
std::vector<bool> reachable_blocks(const FlowGraph& g);

// 每块一行，像 "B1 [2, 3) -> B3 B2"，调试和写报告用
std::string dump_flow_graph(const FlowGraph& g);

}  // namespace pl0::opt
