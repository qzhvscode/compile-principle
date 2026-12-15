#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "pl0/source.hpp"

namespace pl0::lsp {

/// LSP Position：0 起行号 + 0 起 UTF-16 码元列。
struct Position {
  std::uint32_t line = 0;
  std::uint32_t character = 0;
};

struct Range {
  Position start{};
  Position end{};
};

/// LSP 的 (行, UTF-16 码元列) → 编译器内部 SourcePos（1 起行号、1 起 UTF-8 字节列）。
std::optional<SourcePos> lsp_to_source(std::string_view source, Position position);

/// 编译器内部 SourcePos → LSP Position（0 起行号、UTF-16 码元列）。
Position source_to_lsp(std::string_view source, SourcePos position);

/// 编译器内部 SourceRange → LSP Range。
Range source_range_to_lsp(std::string_view source, SourceRange range);

/// 源码 UTF-8 字节偏移 → LSP Position。
Position offset_to_lsp(std::string_view source, std::uint32_t offset);

/// 文档末尾的 LSP Position（替换整篇文档时使用）。
Position document_end(std::string_view source);

}  // namespace pl0::lsp
