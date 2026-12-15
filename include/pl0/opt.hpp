// 优化 pass 接口与优化备注（remarks）。负责人 C。
// 契约状态：草案（docs/contracts.md §6）
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "pl0/prov.hpp"
#include "pl0/quad.hpp"
#include "pl0/symbol.hpp"

namespace pl0::opt {

/// 优化备注：做了什么（Applied），或者为什么没做（Missed）。
enum class RemarkKind : std::uint8_t { Applied, Missed };

struct Remark {
  RemarkKind kind = RemarkKind::Applied;
  std::string_view pass;   ///< 产生备注的 pass，如 "local"
  SymId proc = 0;          ///< 所在过程，主程序为 0
  std::uint32_t quad = 0;  ///< 该 pass 输入中的四元式下标
  ProvId prov = kNoProv;   ///< 该四元式的溯源编号
  std::string message;     ///< 中文说明
};

/// 一个 pass：原地改写 Module（输入输出同构），返回是否有改动。
/// 删除四元式后必须重映射本函数全部跳转下标；不得调换 call、read、write、param
/// 和可能除零的 Div / Mod 的相对次序。
using PassFn = bool (*)(Module&, std::vector<Remark>&);

struct Pass {
  std::string_view name;   ///< 短名，备注和命令行使用
  std::string_view title;  ///< 中文名
  int level;               ///< 从哪个 -O 级别开始启用
  PassFn run;
};

/// 全部 pass，按每轮的执行顺序排列。
std::span<const Pass> passes() noexcept;

struct Stats {
  std::size_t quads_before = 0;  ///< 优化前四元式条数（全部函数合计）
  std::size_t quads_after = 0;
  int rounds = 0;  ///< 实际运行的轮数
};

/// 按优化级别运行 pass：
///   0 不优化；
///   1 基本块内 DAG 优化 + 删除不可达代码和无用赋值，跑一轮；
///   2 再加常量条件跳转化简、循环不变运算外提、强度削弱与删除归纳变量，反复运行直到没有改动（最多 8 轮）。
/// remarks 为空指针时不收集备注。级别不是 0、1、2 时抛 std::invalid_argument。
Stats optimize(Module& module, int level, std::vector<Remark>* remarks = nullptr);

/// 形如 "[local] 已优化 过程 s0 第 4 条：合并已知量：2 * 3 = 6"。
std::string to_string(const Remark& remark);

}  // namespace pl0::opt
