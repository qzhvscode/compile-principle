#pragma once

#include <locale>
#include <optional>
#include <sstream>
#include <string_view>

#include "pl0/source.hpp"

namespace pl0::explain::json_text {

inline std::ostringstream stream() {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  return out;
}

inline void write_string(std::ostream& out, std::string_view value) {
  constexpr std::string_view hex = "0123456789abcdef";
  out.put('"');
  for (char byte : value) {
    if (byte == '"' || byte == '\\') {
      out.put('\\').put(byte);
    } else if (const auto code = static_cast<unsigned char>(byte); code < 0x20) {
      out << "\\u00" << hex[code >> 4] << hex[code & 0xf];
    } else {
      out.put(byte);
    }
  }
  out.put('"');
}

inline void write_pos(std::ostream& out, SourcePos pos) {
  out << "{\"line\":" << pos.line << ",\"col\":" << pos.col << ",\"offset\":" << pos.offset << '}';
}

inline void write_range(std::ostream& out, const SourceRange& range) {
  out << "{\"file\":" << range.file << ",\"begin\":";
  write_pos(out, range.begin);
  out << ",\"end\":";
  write_pos(out, range.end);
  out << '}';
}

inline void write_range(std::ostream& out, const std::optional<SourceRange>& range) {
  if (range)
    write_range(out, *range);
  else
    out << "null";
}

template <typename Integer>
void write_nullable(std::ostream& out, std::optional<Integer> value) {
  if (value)
    out << *value;
  else
    out << "null";
}

}  // namespace pl0::explain::json_text
