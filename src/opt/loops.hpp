// 循环的查找：必经结点、回边、自然循环（课件第 10 章 10.3 循环优化的前提）。负责人 C。
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "cfg.hpp"

namespace pl0::opt {

/// dom[n][d] 为真表示 d 是 n 的必经结点（d DOM n）：从首结点到 n 的每条路径都经过 d。
/// 从首结点不可到达的块整行为假。
using Dominators = std::vector<std::vector<bool>>;

/// 迭代求必经结点集：D(首结点) = {首结点}；其余结点 D(n) = {n} ∪ ⋂ D(p)（p 是 n 的前驱），
/// 初值取全集，反复计算到不再变化。
Dominators dominators(const FlowGraph& g);

/// 回边 n → d：d 是 n 的必经结点。
struct BackEdge {
  std::size_t from = 0;  ///< n
  std::size_t to = 0;    ///< d，循环入口
};
std::vector<BackEdge> back_edges(const FlowGraph& g, const Dominators& dom);

struct Loop {
  std::size_t header = 0;            ///< 入口结点 d
  std::vector<std::size_t> latches;  ///< 回边的起点 n
  std::vector<std::size_t> blocks;   ///< 循环中的结点，升序
  std::vector<bool> contains;        ///< 按块编号查是否在循环中
  std::vector<std::size_t> exits;    ///< 出口结点：有后继不在循环中的结点，升序
};

/// 回边 n → d 的自然循环 = {d} ∪ {不经过 d 就能到达 n 的结点}。
/// 同一入口的几条回边合并成一个循环。按结点数升序返回（内层循环在前）。
std::vector<Loop> natural_loops(const FlowGraph& g, const Dominators& dom);

/// 每块一行，形如 "B2: {B0, B1, B2}"。
std::string dump_dominators(const Dominators& dom);
/// 每个循环一行，形如 "入口 B1：{B1, B2, B3}，回边 B3→B1，出口 {B1}"。
std::string dump_loops(const std::vector<Loop>& loops);

}  // namespace pl0::opt
