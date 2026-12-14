// 假想栈式机指令（大纲规定的十条 + 三条扩展）。负责人 D。
// 编号与语义见 docs/contracts.md §8；tests/unit/test_contracts.cpp 锁定了这些编号。
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace pl0 {

/// 功能码 F。前十条与大纲完全一致；LDA/LDI/STI 只在 --ext=array,ref 时出现。
enum class Op : std::uint8_t {
  LIT, OPR, LOD, STO, CAL, INT, JMP, JPC, RED, WRT,
  LDA, LDI, STI,  // [扩展]
};

/// OPR 的 A 段子码（与大纲示例一致：2 为加、12 为大于）。
enum class Opr : std::int32_t {
  Ret = 0,
  Neg = 1,
  Add = 2,
  Sub = 3,
  Mul = 4,
  Div = 5,
  Odd = 6,
  Mod = 7,   // [扩展]
  Eq  = 8,
  Ne  = 9,
  Lt  = 10,
  Ge  = 11,
  Gt  = 12,
  Le  = 13,
  // 14–16 保留（大纲提到 16 为读入；本组用 RED 指令，16 保留兼容）
};

/// 一条指令 (F, L, A)。
struct Instr {
  Op f = Op::LIT;
  std::int32_t l = 0;  ///< 层差
  std::int32_t a = 0;  ///< 常数 / 偏移 / 地址 / OPR 子码
};

std::string_view op_name(Op op) noexcept;       ///< "LIT" …
bool is_extension(Op op) noexcept;              ///< LDA/LDI/STI 为 true
std::string_view opr_name(std::int32_t a) noexcept;  ///< OPR 子码的含义，未定义返回 "?"
std::string to_string(const Instr& ins);        ///< 形如 "LOD 1,3"

/// 活动记录中三个连接单元的位置（相对基址 B）。
inline constexpr std::int32_t kSL = 0;
inline constexpr std::int32_t kDL = 1;
inline constexpr std::int32_t kRA = 2;
inline constexpr std::int32_t kFirstLocal = 3;   ///< 第一个形参 / 局部量的偏移
inline constexpr std::int32_t kRetSlot = -1;     ///< --ext=func 的返回值槽

}  // namespace pl0
