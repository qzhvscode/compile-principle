// 全链路溯源（独创点②，负责人 B）。
// 每个产物（Token、符号、四元式、P-code、VM 步）都有唯一 ProvId，并登记“它来自谁”。
// 契约状态：草案（docs/contracts.md §7）
#pragma once

#include <cstdint>

namespace pl0 {

/// 0 表示“无来源 / 未登记”。
using ProvId = std::uint32_t;
inline constexpr ProvId kNoProv = 0;

/// 产物所属阶段。
enum class Stage : std::uint8_t {
  Source,
  Token,
  Parse,
  Symbol,
  Quad,
  Opt,
  PCode,
  Wasm,
  Run,
};

}  // namespace pl0
