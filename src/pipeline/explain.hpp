#pragma once

#include <cstdint>
#include <memory>
#include <span>

// 讲解与自测消费者共用的编译视图。
#include "../explain/diag_catalog.hpp"
#include "../explain/json_text.hpp"
#include "../explain/query.hpp"
#include "../ir/forms.hpp"
#include "pipeline.hpp"

namespace pl0::pipeline {

/// 复用一次编译的树、四元式视图和溯源图。result 须比索引存活更久且保持不变。
class ExplainIndex {
 public:
  explicit ExplainIndex(const CompileResult& result,
                        std::span<const explain::DownstreamRecord> downstream = {});
  ExplainIndex(CompileResult&&, std::span<const explain::DownstreamRecord> = {}) = delete;
  ~ExplainIndex();

  const explain::ParseTree& tree() const noexcept;
  explain::ExplainReport explain_at(std::uint32_t line, std::uint32_t col) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

/// 两档均可单独使用 explain::explain_code 查询诊断编号。
/// 按位置讲解要求 Advanced 和 record_events。
explain::ExplainReport explain_at(const CompileResult& result, std::uint32_t line, std::uint32_t col,
                                  std::span<const explain::DownstreamRecord> downstream = {});

}  // namespace pl0::pipeline
