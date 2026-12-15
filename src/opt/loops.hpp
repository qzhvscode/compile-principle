/*
 * 程序名：loops.hpp
 * 所属模块：代码优化（C 负责）
 * 功能：循环的查找：必经结点、回边、自然循环（课件第 10 章 10.3，循环优化的前提）。
 * 主要内容：结构体 BackEdge、Loop；函数 dominators、back_edges、natural_loops
 * 作者：刘通良（C）    日期：2026-12-14
 */
#pragma once

#include <string>
#include <vector>

#include "cfg.hpp"

namespace pl0::opt {

// dom[n][d] 为 true 表示 d 是 n 的必经结点（d DOM n）：从首结点到 n 的每条路都经过 d。
// 从首结点走不到的块，整行都是 false
typedef std::vector<std::vector<bool>> Dominators;

// 求必经结点
Dominators dominators(const FlowGraph& g);

// 回边 n → d：d 是 n 的必经结点
struct BackEdge {
  std::size_t from = 0;  // n
  std::size_t to = 0;    // d，循环的入口
};
std::vector<BackEdge> back_edges(const FlowGraph& g, const Dominators& dom);

// 一个自然循环
struct Loop {
  std::size_t header = 0;            // 入口结点 d
  std::vector<std::size_t> latches;  // 回边的起点 n（可能有好几条回边）
  std::vector<std::size_t> blocks;   // 循环里的结点，从小到大
  std::vector<bool> contains;        // contains[b] 表示块 b 在不在循环里
  std::vector<std::size_t> exits;    // 出口结点：有后继不在循环里的结点，从小到大
};

// 求所有自然循环，结点少的（内层循环）排在前面
std::vector<Loop> natural_loops(const FlowGraph& g, const Dominators& dom);

// 每块一行，像 "B2: {B0, B1, B2}"
std::string dump_dominators(const Dominators& dom);
// 每个循环一行，像 "入口 B1：{B1, B2, B3}，回边 B3→B1，出口 {B1}"
std::string dump_loops(const std::vector<Loop>& loops);

}  // namespace pl0::opt
