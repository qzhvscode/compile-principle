#pragma once

#include <cstdint>
#include <span>

#include "../explain/query.hpp"
#include "pipeline.hpp"

namespace pl0::pipeline {

/// 两档均可单独使用 explain::explain_code 查询诊断编号。
/// 按位置讲解要求 Advanced 和 record_events。
explain::ExplainReport explain_at(const CompileResult& result, std::uint32_t line, std::uint32_t col,
                                  std::span<const explain::DownstreamRecord> downstream = {});

}  // namespace pl0::pipeline
