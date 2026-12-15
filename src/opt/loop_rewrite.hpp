// 循环优化共用的分析结果与改写工具：代码外提（licm.cpp）和强度削弱、删除归纳变量（ivopt.cpp）
// 都要在循环入口前放前置结点，并在删除、插入四元式后重定位跳转。负责人 C。
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cfg.hpp"
#include "liveness.hpp"
#include "loops.hpp"
#include "pl0/quad.hpp"
#include "reaching.hpp"

namespace pl0::opt {

/// 一个函数的流图、必经结点、到达定值、活跃变量，以及每条四元式的引用 / 定值。
struct LoopAnalysis {
  FlowGraph g;
  Dominators dom;
  ReachingDefs rd;
  Liveness lv;
  std::vector<UseDef> ud;

  LoopAnalysis(const Module& m, const Function& f);

  /// 第 i 条四元式是否在循环 L 中（不可到达的四元式不在任何循环中）。
  bool in_loop(const Loop& loop, std::size_t i) const;
  /// 循环 L 的全部四元式下标，升序。
  std::vector<std::size_t> loop_quads(const Loop& loop) const;
  /// 入口结点的第一条四元式下标。
  std::size_t header_quad(const Loop& loop) const { return g.blocks[loop.header].begin; }
  /// v 离开 L 后是否活跃：看每条出循环的边的目标结点入口。
  bool live_after(const Loop& loop, Var v) const;
};

/// 能不能在入口前放前置结点；不能时返回原因。
std::optional<std::string> preheader_obstacle(const Function& f, const LoopAnalysis& a,
                                              const Loop& loop);

/// 按原下标改写函数 f：
///  - 在入口 h 之前插入前置结点 pre；循环外跳到 h 的跳转改跳前置结点，循环内的（回边）仍跳 h；
///  - 删除 removed 标记的四元式；
///  - after 非空时，after[i] 紧跟在第 i 条之后插入（第 i 条被删除也照样插入，占它的位置）。
/// 跳到第 i 条的跳转改跳它的新位置；第 i 条被删除时改跳 after[i] 的第一条，
/// after[i] 也为空则顺延到下一条。插入的四元式不能是跳转。Label 目标一并改成下标。
void rewrite_loop(Function& f, std::size_t h, const std::vector<Quad>& pre,
                  const std::vector<bool>& in_loop, const std::vector<bool>& removed,
                  const std::vector<std::vector<Quad>>& after = {});

/// 本函数还没用过的最小临时量编号。
std::int64_t first_free_temp(const Function& f);

/// 形如 "B3"。
std::string block_name(std::size_t b);

}  // namespace pl0::opt
