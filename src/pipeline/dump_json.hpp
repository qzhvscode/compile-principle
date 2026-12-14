#pragma once

#include <span>
#include <string>
#include <string_view>

#include "pipeline.hpp"

namespace pl0::pipeline {

/// 导出请求的视图。tokens 由 A 侧接口提供，未知视图抛出 std::invalid_argument。
std::string dump_json(const CompileResult& result, std::span<const std::string_view> views);

}  // namespace pl0::pipeline
