// 基本块划分与程序流图（课件第 10 章 10.2.1）。负责人 C。
#pragma once

#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "pl0/quad.hpp"
#include "quad_util.hpp"

namespace pl0::opt {

inline constexpr std::size_t kNoBlock = std::numeric_limits<std::size_t>::max();

/// 跳转四元式在本函数中的目标下标：QuadIndex 直接给出；Label 找同号的 Label 四元式。
/// 不是跳转或目标无效时返回空。
std::optional<std::size_t> jump_target(const Function& f, const Quad& q);

struct BasicBlock {
  std::size_t begin = 0;          ///< 入口语句下标
  std::size_t end = 0;            ///< 最后一条语句之后
  std::vector<std::size_t> succ;  ///< 后继块编号
  std::vector<std::size_t> pred;  ///< 前驱块编号
};

struct FlowGraph {
  std::vector<BasicBlock> blocks;     ///< blocks[0] 是首结点
  std::vector<std::size_t> block_of;  ///< 四元式下标 → 所在块；不在任何块中（不可到达）为 kNoBlock
};

/// 入口语句：① 程序首句；② 跳转到达的语句；③ 条件跳转的次句。按下标升序返回。
/// 跳转目标无效时抛 std::invalid_argument。
std::vector<std::size_t> find_leaders(const Function& f);

/// 每个入口语句开始一个基本块，到下一个入口语句之前、一条跳转语句或停语句（Ret）为止。
FlowGraph build_flow_graph(const Function& f);

/// 从首结点出发沿流图边能到达的块。
std::vector<bool> reachable_blocks(const FlowGraph& g);

/// 每块一行，形如 "B1 [2, 3) -> B3 B2"，供报告与调试使用。
std::string dump_flow_graph(const FlowGraph& g);

}  // namespace pl0::opt
