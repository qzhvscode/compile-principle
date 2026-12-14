#pragma once

#include <map>

#include "pl0/quad.hpp"
#include "program.hpp"

namespace pl0::backend {
// 公共草案用 level/offset 定位符号，但同一词法层可以有多个兄弟过程。
// 这里的归属来自 B 的作用域栈。只需列举嵌套过程和非主帧变量；根帧用 0。
// 单个过程的形参可直接从 Symbol::params 确定归属。
struct ModuleLayout {
  std::map<SymId, SymId> owners;
  std::map<ProvId, SourceRange> sources;
};

// 输入 B/C 共享的中间表示；每条生成指令保留源四元式的 ProvId。
// Label/Enter/Nop 是标记，不产生额外的运行时指令。
Program compile_module(const Module& module, const ModuleLayout& layout = {},
                       bool optimize = false);
}  // namespace pl0::backend
