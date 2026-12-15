/*
 * 程序名：passes.hpp
 * 所属模块：代码优化（C 负责）
 * 功能：各个优化 pass 的入口函数声明，在 pass_manager.cpp 里登记。
 * 主要内容：run_local、run_branch、run_dce、run_licm、run_iv；compact；调试用的 dump_* 函数
 * 作者：刘通良（C）    日期：2026-12-14
 */
#pragma once

#include <string>
#include <vector>

#include "dag.hpp"
#include "pl0/opt.hpp"

namespace pl0::opt {

// local：基本块内 DAG 优化（合并已知量、删除公共子表达式、常量传播、复写传播、代数化简）
bool run_local(Module& m, std::vector<Remark>& remarks);
// branch：操作数都是常数的条件跳转改成无条件跳转或者删掉；删掉跳到下一条的无条件跳转
bool run_branch(Module& m, std::vector<Remark>& remarks);
// dce：删除不可达代码；按活跃变量删除无用赋值
bool run_dce(Module& m, std::vector<Remark>& remarks);
// licm：代码外提（三个条件见 licm.cpp）
bool run_licm(Module& m, std::vector<Remark>& remarks);
// iv：强度削弱与删除归纳变量（课件 10.3.2、10.3.3，见 ivopt.cpp）
bool run_iv(Module& m, std::vector<Remark>& remarks);

// 删掉 nop，并把跳到被删位置的跳转改成跳到它后面第一条留下的四元式。返回有没有删掉东西
bool compact(Function& f);

// 对一个函数逐个基本块做 local 优化（不压缩），返回每个块构造出来的 DAG
std::vector<Dag> optimize_blocks(const Module& m, Function& f, std::vector<Remark>& remarks,
                                 bool& changed);

// 第 index 个函数的程序流图、必经结点和自然循环（写报告、调试用）
std::string dump_loop_analysis(const Module& m, std::size_t index);

// 在 Module 的副本上对第 index 个函数跑 local，输出每个基本块的 DAG（写报告、调试用）
std::string dump_dags(const Module& m, std::size_t index);

}  // namespace pl0::opt
