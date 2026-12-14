#pragma once

#include <span>
#include <string>

#include "quad_builder.hpp"

namespace pl0::ir {

/// 返回 JSON 数组值；调用方可将它们写入版本化的导出对象。
std::string quad_json(const Module& module);
std::string backpatch_json(std::span<const PatchEntry> ledger);

}  // namespace pl0::ir
