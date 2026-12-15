#include "convert.hpp"

#include <algorithm>
#include <cstddef>

namespace pl0::lsp {
namespace {

struct LineBounds {
  std::uint32_t start = 0;
  std::uint32_t content_end = 0;
  std::uint32_t next = 0;
};

LineBounds line_bounds(std::string_view source, std::uint32_t line0) {
  std::uint32_t current = 0;
  std::uint32_t start = 0;
  const auto size = static_cast<std::uint32_t>(source.size());
  for (std::uint32_t i = 0; i <= size; ++i) {
    if (i != size && source[i] != '\n') continue;
    if (current == line0) {
      std::uint32_t end = i;
      if (end > start && source[end - 1] == '\r') --end;
      return {start, end, i < size ? i + 1 : i};
    }
    if (i == size) break;
    ++current;
    start = i + 1;
  }
  return {size, size, size};
}

void decode_utf8(std::string_view text, std::size_t& index, std::uint32_t& cp, std::size_t& length) {
  const unsigned char first = static_cast<unsigned char>(text[index]);
  cp = first;
  length = 1;
  if (first < 0x80) return;
  std::size_t expected = 0;
  std::uint32_t value = 0;
  if ((first & 0xE0) == 0xC0) {
    expected = 2;
    value = first & 0x1F;
  } else if ((first & 0xF0) == 0xE0) {
    expected = 3;
    value = first & 0x0F;
  } else if ((first & 0xF8) == 0xF0) {
    expected = 4;
    value = first & 0x07;
  } else {
    cp = 0xFFFD;
    return;
  }
  if (index + expected > text.size()) {
    cp = 0xFFFD;
    return;
  }
  for (std::size_t i = 1; i < expected; ++i) {
    const unsigned char next = static_cast<unsigned char>(text[index + i]);
    if ((next & 0xC0) != 0x80) {
      cp = 0xFFFD;
      return;
    }
    value = (value << 6) | (next & 0x3F);
  }
  cp = value;
  length = expected;
}

std::uint32_t utf16_units(std::string_view text) {
  std::uint32_t units = 0;
  std::size_t index = 0;
  while (index < text.size()) {
    std::uint32_t cp = 0;
    std::size_t length = 0;
    decode_utf8(text, index, cp, length);
    units += cp > 0xFFFF ? 2U : 1U;
    index += length;
  }
  return units;
}

std::uint32_t byte_index_for_utf16(std::string_view line, std::uint32_t character) {
  std::uint32_t units = 0;
  std::size_t index = 0;
  while (index < line.size()) {
    std::uint32_t cp = 0;
    std::size_t length = 0;
    decode_utf8(line, index, cp, length);
    const std::uint32_t cp_units = cp > 0xFFFF ? 2U : 1U;
    if (units + cp_units > character) break;
    units += cp_units;
    index += length;
  }
  return static_cast<std::uint32_t>(index);
}

}  // namespace

std::optional<SourcePos> lsp_to_source(std::string_view source, Position position) {
  const LineBounds bounds = line_bounds(source, position.line);
  const std::string_view line = source.substr(bounds.start, bounds.content_end - bounds.start);
  const std::uint32_t byte_index = byte_index_for_utf16(line, position.character);
  SourcePos out;
  out.line = position.line + 1;
  out.col = byte_index + 1;
  out.offset = bounds.start + byte_index;
  return out;
}

Position source_to_lsp(std::string_view source, SourcePos position) {
  const std::uint32_t line0 = position.line > 0 ? position.line - 1 : 0;
  const LineBounds bounds = line_bounds(source, line0);
  const std::string_view line = source.substr(bounds.start, bounds.content_end - bounds.start);
  const std::uint32_t col0 = position.col > 0 ? position.col - 1 : 0;
  const std::uint32_t byte_index = std::min(col0, static_cast<std::uint32_t>(line.size()));
  Position out;
  out.line = line0;
  out.character = utf16_units(line.substr(0, byte_index));
  return out;
}

Range source_range_to_lsp(std::string_view source, SourceRange range) {
  return {source_to_lsp(source, range.begin), source_to_lsp(source, range.end)};
}

Position offset_to_lsp(std::string_view source, std::uint32_t offset) {
  const auto size = static_cast<std::uint32_t>(source.size());
  const std::uint32_t clamped = std::min(offset, size);
  std::uint32_t line0 = 0;
  std::uint32_t line_start = 0;
  for (std::uint32_t i = 0; i < clamped; ++i) {
    if (source[i] == '\n') {
      ++line0;
      line_start = i + 1;
    }
  }
  std::string_view line = source.substr(line_start, clamped - line_start);
  if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
  Position out;
  out.line = line0;
  out.character = utf16_units(line);
  return out;
}

Position document_end(std::string_view source) {
  std::uint32_t line0 = 0;
  std::uint32_t line_start = 0;
  for (std::uint32_t i = 0; i < source.size(); ++i) {
    if (source[i] == '\n') {
      ++line0;
      line_start = i + 1;
    }
  }
  std::string_view tail = source.substr(line_start);
  if (!tail.empty() && tail.back() == '\r') tail.remove_suffix(1);
  Position out;
  out.line = line0;
  out.character = utf16_units(tail);
  return out;
}

}  // namespace pl0::lsp
