// 符号表项。负责人 B。
// 契约状态：草案（docs/contracts.md §5）
#pragma once

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "pl0/prov.hpp"
#include "pl0/source.hpp"
#include "pl0/token.hpp"

namespace pl0 {

enum class SymKind : std::uint8_t {
  Const,
  Var,
  Param,      ///< 值参（大纲）
  RefParam,   ///< 引用参数（--ext=ref）
  Proc,
  Func,       ///< --ext=func
  Array,      ///< --ext=array
};

using SymId = std::uint32_t;

inline constexpr SymId kNoSym = std::numeric_limits<SymId>::max();
inline constexpr NameId kNoName = std::numeric_limits<NameId>::max();

struct Usage {
  std::uint32_t references = 0;  ///< 成功绑定的读、写、调用引用总数
  std::uint32_t reads = 0;
  std::uint32_t calls = 0;
  bool assigned = false;  ///< 源码赋值或 read 写入，入口置零不计
};

struct ArrayDimension {
  std::int32_t lower = 0;
  std::int32_t upper = 0;
};

struct ArrayInfo {
  std::vector<ArrayDimension> dimensions;  ///< 声明顺序，维数由长度给出
  std::uint32_t element_size = 0;         ///< 以运行栈单元计，0 表示未设置
};

struct Symbol {
  SymId id = 0;
  std::string name;
  SymKind kind = SymKind::Var;
  std::int32_t level = 0;    ///< 声明所在层：在主程序块中声明为 0；主程序合成符号为 -1
  std::int32_t offset = 0;   ///< Var/Param：相对本帧基址 B 的偏移（从 3 起）
  std::int64_t value = 0;    ///< Const：常量值
  std::int32_t entry = -1;   ///< Proc/Func：独立入口标记，机器地址由后端分配
  std::int32_t frame_size = 0;          ///< Proc/Func：帧大小（3 + 形参 + 局部 + 临时）
  std::vector<SymId> params;            ///< Proc/Func：形参符号
  SourceRange decl{};
  ProvId prov = kNoProv;
  NameId name_id = kNoName;  ///< 与 Ident 的词法名字编号相同
  SymId scope = kNoSym;     ///< 声明归属的过程符号；主程序块为 0
  Usage use{};
  ArrayInfo array{};       ///< 数组扩展占位
};

}  // namespace pl0
