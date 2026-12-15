/*
 * 程序名：opt.hpp
 * 所属模块：代码优化（C 负责），是 C 和 B、D 之间的接口
 * 功能：优化器对外的接口：优化备注 Remark、pass 表、入口函数 optimize。
 *       B 生成四元式，C 在原地优化，D 再从优化后的四元式生成 P-code。
 * 主要内容：结构体 Remark、Pass、Stats；函数 passes、optimize、to_string
 * 作者：刘通良（C）    日期：2026-12-14
 */
// 契约状态：草案（docs/contracts.md §6）
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "pl0/prov.hpp"
#include "pl0/quad.hpp"
#include "pl0/symbol.hpp"

namespace pl0::opt {

// 优化备注：做了什么（Applied），或者为什么没做（Missed）
enum class RemarkKind { Applied, Missed };

struct Remark {
  RemarkKind kind = RemarkKind::Applied;
  std::string pass;        // 产生备注的 pass，比如 "local"
  SymId proc = 0;          // 在哪个过程里，主程序是 0
  std::uint32_t quad = 0;  // 这个 pass 处理时的第几条四元式
  ProvId prov = kNoProv;   // 这条四元式的溯源编号
  std::string message;     // 中文说明
};

// 一个 pass：在原地改写 Module（改完还是 Module），返回有没有改动。
// 删了四元式以后要把本函数所有跳转下标重新对上；不能调换 call、read、write、param
// 和可能除零的 / 、mod 的先后次序。
typedef bool (*PassFn)(Module&, std::vector<Remark>&);

struct Pass {
  std::string name;   // 短名，备注和命令行用
  std::string title;  // 中文名
  int level;          // 从哪个 -O 级别开始用
  PassFn run;
};

// 全部 pass，按每轮执行的顺序排
const std::vector<Pass>& passes();

struct Stats {
  std::size_t quads_before = 0;  // 优化前四元式条数（所有函数加起来）
  std::size_t quads_after = 0;
  int rounds = 0;  // 实际跑了几轮
};

// 按优化级别跑 pass：
//   0 不优化；
//   1 基本块内 DAG 优化 + 删除不可达代码和无用赋值，跑一轮；
//   2 再加常量条件跳转化简、代码外提、强度削弱与删除归纳变量，反复跑到没有改动为止（最多 8 轮）。
// remarks 是空指针时不收集备注。级别不是 0、1、2 时抛 std::invalid_argument。
Stats optimize(Module& module, int level, std::vector<Remark>* remarks = nullptr);

// 写成 "[local] 已优化 过程 s0 第 4 条：合并已知量：2 * 3 = 6" 的样子
std::string to_string(const Remark& remark);

}  // namespace pl0::opt
