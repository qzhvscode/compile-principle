#pragma once

#include <iosfwd>
#include <map>

#include "pl0/quad.hpp"
#include "program.hpp"

namespace pl0::explain {
class ProvRegistry;
}

namespace pl0::backend {
// 源位置可从 B 的溯源表传入。帧归属直接读取公共 Symbol::scope。
struct ModuleLayout {
  std::map<ProvId, SourceRange> sources;
};

// 传入注册表时为指令登记以四元式为父节点的 PCode 编号，否则沿用源四元式的编号。
// Label/Enter/Nop 是标记，不产生额外的运行时指令。
Program compile_module(const Module& module, const ModuleLayout& layout = {}, bool optimize = false,
                       std::istream* rules = nullptr, explain::ProvRegistry* registry = nullptr);
}  // namespace pl0::backend
