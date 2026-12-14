// 源码位置。全组共用。
// 契约状态：草案（M0 契约会定稿，见 docs/contracts.md §1）
#pragma once

#include <cstdint>

namespace pl0 {

/// 行、列均从 1 开始；列按 UTF-8 字节计，Tab 计 1 列（LSP 交互时换算为 UTF-16）。
struct SourcePos {
  std::uint32_t line = 1;
  std::uint32_t col = 1;
  std::uint32_t offset = 0;  ///< 从文件开头起的字节偏移，0 起
};

/// 左闭右开区间 [begin, end)。
struct SourceRange {
  std::uint32_t file = 0;  ///< 文件编号（多文件 / C− 时使用），单文件恒为 0
  SourcePos begin{};
  SourcePos end{};
};

}  // namespace pl0
