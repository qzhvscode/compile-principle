// 优化各 pass 共用的四元式小工具：分类、操作数、32 位常量运算。负责人 C。
#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "pl0/quad.hpp"

namespace pl0::opt {

bool is_conditional(QOp op) noexcept;  ///< JEq…JGe 与 Jz
bool is_jump(QOp op) noexcept;         ///< Jmp 或条件跳转
bool is_binary(QOp op) noexcept;       ///< Add、Sub、Mul、Div、Mod
bool is_arith(QOp op) noexcept;        ///< 双目运算加 Neg、Odd：有结果、无其他副作用（除法可能陷入）
bool is_extended_op(QOp op) noexcept;  ///< RetVal、LoadIdx、StoreIdx、AddrOf、LoadInd、StoreInd
bool is_extended_quad(const Quad& q) noexcept;  ///< 扩展操作或带返回值的 Call
std::optional<std::uint32_t> first_extended_quad(const Function& f) noexcept;
bool has_extended_quads(const Function& f) noexcept;
std::string_view qop_name(QOp op) noexcept;  ///< "+"、"j<" …

/// 可以被赋值的存储单元：临时量（本函数内编号）或变量 / 形参符号。
struct Var {
  bool temp = false;
  std::int64_t id = 0;
  auto operator<=>(const Var&) const = default;
};

/// 操作数若是临时量或变量 / 形参，返回对应的 Var；常数、const 符号、过程名等返回空。
std::optional<Var> as_var(const Module& m, const Operand& x);
Operand to_operand(Var v);
std::string operand_name(const Module& m, const Operand& x);  ///< 变量用源程序名，临时量为 t0…
std::string var_name(const Module& m, Var v);
std::string quad_text(const Module& m, const Quad& q);  ///< "(+, x, 1, t0)"

/// 32 位补码回绕。
std::int32_t wrap32(std::int64_t v) noexcept;
/// 按 docs/language-spec.md §5 计算 a op b（单目运算忽略 b）。
/// 除数为 0 返回空：编译期不折叠，留给运行时报错。INT_MIN / -1 回绕为 INT_MIN。
std::optional<std::int32_t> fold(QOp op, std::int32_t a, std::int32_t b) noexcept;
/// 条件跳转在常量操作数上是否成立（Jz 只看 a 是否为 0）。
bool holds(QOp op, std::int32_t a, std::int32_t b) noexcept;
/// 操作数若是 32 位范围内的字面量或 const 符号，返回它的值。
std::optional<std::int32_t> constant_of(const Module& m, const Operand& x);

}  // namespace pl0::opt
