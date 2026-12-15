// 四元式中间代码。负责人 B（生成）、C（优化）、D（代码生成）。
// 优化 pass 的输入输出都是它（同构），见 docs/contracts.md §6。
// 契约状态：草案
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "pl0/prov.hpp"
#include "pl0/symbol.hpp"

namespace pl0 {

enum class QOp : std::uint8_t {
  // 运算：(op, a1, a2, res)
  Add, Sub, Mul, Div, Mod, Neg, Odd,
  Assign,        // (:=, a1, -, res)
  // 跳转：res 为同一 Function.code 的下标，待回填时为 None
  Jmp,           // (j, -, -, index)
  JEq, JNe, JLt, JLe, JGt, JGe,   // (jrop, a1, a2, index)
  Jz,            // (jz, a1, -, index)：a1 为 0 则跳（JPC 语义）
  Label,         // (label, -, -, label_id)：优化与后端的可选标记
  // 过程
  Param,         // (param, a1, -, -)
  Call,          // (call, proc, argc, - | res)：PL/0 保持 res=None；扩展带返回值调用可填 Temp/Var
  Ret,           // (ret, -, -, -)
  Enter,         // (enter, proc, -, -)：过程入口（帧分配、局部量置零）
  // 输入输出
  Read,          // (read, -, -, res)
  Write,         // (write, a1, -, -)
  Nop,
  // 扩展（数组、地址/间接访存与函数返回值；仅在 Nop 后追加，既有编号 0–23 不变）
  RetVal,        // (retval, v, -, -)：写当前帧返回槽（kRetSlot = -1）
  LoadIdx,       // (loadidx, arr, idx, res)：按 0 起下标读局部/外层数组（带 BND 越界检查）
  StoreIdx,      // (storeidx, arr, idx, v)：按 0 起下标写局部/外层数组（带 BND 越界检查）
  AddrOf,        // (addr, sym, -, res)：取符号运行栈基址（供数组按地址传参等）
  LoadInd,       // (loadind, ptr, -, res)：按指针地址间接读
  StoreInd,      // (storeind, ptr, v, -)：按指针地址间接写
};

struct Operand {
  enum class Kind : std::uint8_t { None, Const, Sym, Temp, Label, QuadIndex } kind = Kind::None;
  std::int64_t value = 0;  ///< Const：值；Sym：SymId；Temp：临时量编号；Label：标号编号；QuadIndex：四元式下标

  static Operand none() { return {}; }
  static Operand constant(std::int64_t v) { return {Kind::Const, v}; }
  static Operand sym(SymId s) { return {Kind::Sym, static_cast<std::int64_t>(s)}; }
  static Operand temp(std::int64_t t) { return {Kind::Temp, t}; }
  static Operand label(std::int64_t l) { return {Kind::Label, l}; }
  static Operand quad_index(std::uint32_t index) { return {Kind::QuadIndex, index}; }
};

struct Quad {
  QOp op = QOp::Nop;
  Operand a1{}, a2{}, res{};
  ProvId prov = kNoProv;
};

/// 一个过程（或主程序）的四元式序列。
struct Function {
  SymId proc = 0;              ///< 主程序为 0
  std::int32_t level = 0;
  std::vector<Quad> code;
};

/// 整个程序的中间表示。
struct Module {
  std::vector<Symbol> symbols;      ///< 按 SymId 下标
  std::vector<Function> functions;  ///< functions[0] 为主程序
};

}  // namespace pl0
