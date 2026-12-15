/*
 * 程序名：liveness.hpp
 * 所属模块：代码优化（C 负责）
 * 功能：活跃变量分析。删除无用赋值要用：给 x 赋值以后 x 不再活跃，这条赋值就是无用的。
 * 主要内容：结构体 UseDef、Liveness；函数 use_def、live_variables
 * 作者：刘通良（C）    日期：2026-12-14
 */
#pragma once

#include <set>
#include <string>
#include <vector>

#include "cfg.hpp"
#include "pl0/quad.hpp"
#include "quad_util.hpp"

namespace pl0::opt {

typedef std::set<Var> VarSet;

// 一条四元式引用了哪些单元（use），确定给哪个单元定值（def）。
//   call：被调过程能读到它看得见的任何变量（嵌套在调用者里面的过程还能读调用者的局部量），
//         所以当成引用了全部变量；它可能改变量，但不一定改，所以不算定值。
//   ret：回到调用者以后，不属于本过程的变量还可能被用到，当成引用了它们；本过程的局部量随着退出就没了。
//   read x：给 x 定值（read 有输入的副作用，不会被删）。
struct UseDef {
  VarSet use;
  bool has_def = false;  // 有没有定值
  Var def;               // has_def 为 true 时才有意义
};
UseDef use_def(const Module& m, const Function& f, const Quad& q);

struct Liveness {
  std::vector<VarSet> in;     // 每个基本块入口处活跃的单元
  std::vector<VarSet> out;    // 每个基本块出口处活跃的单元
  std::vector<VarSet> after;  // 每条四元式执行完以后活跃的单元（不在块里的为空）
};

// 数据流方程：out[B] = B 所有后继的 in 的并集，in[B] = use[B] ∪ (out[B] - def[B])。
// 一开始都是空集，从后往前反复算，直到没有集合再变
Liveness live_variables(const Module& m, const Function& f, const FlowGraph& g);

// 写成 "{x, t0}" 的样子
std::string dump_set(const Module& m, const VarSet& s);

}  // namespace pl0::opt
