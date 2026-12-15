// C− 编译管线与按位置讲解入口。负责人 B。
#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "../explain/query.hpp"
#include "pipeline.hpp"

namespace pl0::pipeline {

/// C− 编译管线：按 CMinusLexer → CMinusParser → EventCheck → CMinusTranslator 装配。
/// 填充字段：profile、executable、module、diags、registry、sources、ledger、symbols、hidden、
/// tokens；当 options.validate_events 为真时填充 violations。
/// 其余 PL/0 专属视图字段（xref、failed_bindings、events_recorded、events_text、
/// recorded_events、bottom_up_equal、bottom_up_ledger、reductions、attribute_graph、
/// parse_tree）暂不提供，保持默认空值。
CompileResult compile_cminus(std::string_view source, const CompileOptions& options = {});

/// 使用 compile_cminus 产出的 registry、sources、tokens、module、symbols、ledger 与下游记录
/// 构造 explain::ExplainIndex 并按 .cm 行列号查询（不依赖 PL/0 语法树或 advanced 档位）。
explain::ExplainReport explain_cminus_at(
    const CompileResult& result, std::uint32_t line, std::uint32_t col,
    std::span<const explain::DownstreamRecord> downstream = {});

}  // namespace pl0::pipeline
