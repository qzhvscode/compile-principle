#pragma once

#include <iosfwd>
#include <map>

#include "pl0/quad.hpp"
#include "program.hpp"

namespace pl0::backend {
// 源位置可从 B 的溯源表传入。帧归属直接读取公共 Symbol::scope。
struct ModuleLayout {
  std::map<ProvId, SourceRange> sources;
};

// 输入 B/C 共享的中间表示；每条生成指令保留源四元式的 ProvId。
// Label/Enter/Nop 是标记，不产生额外的运行时指令。
Program compile_module(const Module& module, const ModuleLayout& layout = {}, bool optimize = false,
                       std::istream* rules = nullptr);
}  // namespace pl0::backend
