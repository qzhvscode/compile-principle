// 符号表项。负责人 B。
// 契约状态：草案（docs/contracts.md §5）
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "pl0/prov.hpp"
#include "pl0/source.hpp"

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

struct Symbol {
  SymId id = 0;
  std::string name;
  SymKind kind = SymKind::Var;
  std::int32_t level = 0;    ///< 声明所在层（主程序 = 0）
  std::int32_t offset = 0;   ///< Var/Param：相对本帧基址 B 的偏移（从 3 起）
  std::int64_t value = 0;    ///< Const：常量值
  std::int32_t entry = -1;   ///< Proc/Func：入口（标号编号，地址在代码生成后确定）
  std::int32_t frame_size = 0;          ///< Proc/Func：帧大小（3 + 形参 + 局部 + 临时）
  std::vector<SymId> params;            ///< Proc/Func：形参符号
  SourceRange decl{};
  ProvId prov = kNoProv;
};

}  // namespace pl0
