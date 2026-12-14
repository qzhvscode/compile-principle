// 到达定值分析（正向数据流）。代码外提判断“不变运算”和三个条件都靠它。负责人 C。
#pragma once

#include <cstddef>
#include <limits>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "cfg.hpp"
#include "pl0/quad.hpp"
#include "quad_util.hpp"

namespace pl0::opt {

/// 过程入口处的“定值”：变量在进入本过程时就有的值（形参的实参值、外层变量的值、局部量的 0）。
inline constexpr std::size_t kEntryDef = std::numeric_limits<std::size_t>::max();

/// (单元, 定值点)：定值点是四元式下标，或 kEntryDef。
using DefFacts = std::set<std::pair<Var, std::size_t>>;

/// 第 i 条四元式是否（可能）给 v 定值：
///  - 确定定值：运算、赋值的结果，read 的目标；
///  - call 可能改写任何变量（不含临时量），算作对每个变量的一次定值，但不注销它们之前的定值。
bool may_define(const Module& m, const Function& f, std::size_t i, Var v);

struct ReachingDefs {
  std::vector<DefFacts> in, out;  ///< 每个基本块入口、出口
  std::vector<DefFacts> before;   ///< 每条四元式执行之前（不在块中的为空）

  /// 到达第 i 条四元式之前、给 v 定值的全部定值点，升序（kEntryDef 排最后）。
  std::vector<std::size_t> defs_of(std::size_t i, Var v) const;
};

/// IN[B] = ∪ OUT[P]（P 是 B 的前驱），OUT[B] = GEN[B] ∪ (IN[B] − KILL[B])；
/// 首结点的 IN 是全部单元的入口定值。从全空开始正序反复迭代到不再变化。
ReachingDefs reaching_definitions(const Module& m, const Function& f, const FlowGraph& g);

/// 形如 "{x@3, x@入口, t0@5}"。
std::string dump_facts(const Module& m, const DefFacts& facts);

}  // namespace pl0::opt
