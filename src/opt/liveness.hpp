// 活跃变量分析（逆向数据流，课件第 10 章“删除无用赋值：定值时不活跃”）。负责人 C。
#pragma once

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "cfg.hpp"
#include "pl0/quad.hpp"
#include "quad_util.hpp"

namespace pl0::opt {

using VarSet = std::set<Var>;

/// 一条四元式引用（use）和确定定值（def）的单元。
///  - call：被调过程可以读任何它看得见的变量（包括调用者的局部量，如果它嵌套在调用者里），
///    所以保守地视为引用全部变量；它可能改写变量，但不是确定定值，不算 def。
///  - ret：返回后调用者还可能用到非本过程的变量，视为引用它们；本过程的局部量随帧销毁。
///  - read x：x 被确定定值（read 本身有输入副作用，永远不会被删）。
struct UseDef {
  VarSet use;
  std::optional<Var> def;
};
UseDef use_def(const Module& m, const Function& f, const Quad& q);

struct Liveness {
  std::vector<VarSet> in, out;  ///< 每个基本块入口、出口活跃的单元
  std::vector<VarSet> after;    ///< 每条四元式执行之后活跃的单元（不在块中的为空）
};

/// 数据流方程：OUT[B] = ∪ IN[S]（S 是 B 的后继），IN[B] = USE[B] ∪ (OUT[B] − DEF[B])，
/// 从全空开始逆序反复迭代，直到没有集合再变化。
Liveness live_variables(const Module& m, const Function& f, const FlowGraph& g);

/// 形如 "{x, t0}"。
std::string dump_set(const Module& m, const VarSet& s);

}  // namespace pl0::opt
