#include "json.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <istream>
#include <limits>
#include <ostream>
#include <sstream>
#include <utility>

namespace pl0::lsp {
namespace {

const std::string kEmptyString;

bool is_json_space(char ch) {
  return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

bool is_digit(char ch) { return ch >= '0' && ch <= '9'; }

void append_utf8(std::string& out, std::uint32_t cp) {
  if (cp <= 0x7F) {
    out += static_cast<char>(cp);
  } else if (cp <= 0x7FF) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp <= 0xFFFF) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

class Parser {
 public:
  Parser(std::string_view text, std::string* error) : text_(text), error_(error) {}

  std::optional<Json> parse() {
    skip_space();
    auto value = parse_value(0);
    if (!value) return std::nullopt;
    skip_space();
    if (pos_ != text_.size()) {
      fail("JSON 末尾有多余字符");
      return std::nullopt;
    }
    return value;
  }

 private:
  void fail(std::string message) {
    if (error_ != nullptr && error_->empty()) *error_ = std::move(message);
  }

  void skip_space() {
    while (pos_ < text_.size() && is_json_space(text_[pos_])) ++pos_;
  }

  bool consume(char expected) {
    if (pos_ < text_.size() && text_[pos_] == expected) {
      ++pos_;
      return true;
    }
    return false;
  }

  std::optional<Json> parse_value(int depth) {
    if (depth > 128) {
      fail("JSON 嵌套过深");
      return std::nullopt;
    }
    if (pos_ >= text_.size()) {
      fail("JSON 意外结束");
      return std::nullopt;
    }
    const char ch = text_[pos_];
    if (ch == '{') return parse_object(depth + 1);
    if (ch == '[') return parse_array(depth + 1);
    if (ch == '"') {
      auto value = parse_string();
      if (!value) return std::nullopt;
      return Json::string(std::move(*value));
    }
    if (ch == 't') {
      if (text_.substr(pos_, 4) == "true") {
        pos_ += 4;
        return Json::boolean(true);
      }
      fail("非法 JSON 字面量");
      return std::nullopt;
    }
    if (ch == 'f') {
      if (text_.substr(pos_, 5) == "false") {
        pos_ += 5;
        return Json::boolean(false);
      }
      fail("非法 JSON 字面量");
      return std::nullopt;
    }
    if (ch == 'n') {
      if (text_.substr(pos_, 4) == "null") {
        pos_ += 4;
        return Json::null();
      }
      fail("非法 JSON 字面量");
      return std::nullopt;
    }
    if (ch == '-' || is_digit(ch)) return parse_number();
    fail("非法 JSON 值");
    return std::nullopt;
  }

  std::optional<std::string> parse_string() {
    if (!consume('"')) {
      fail("缺少字符串引号");
      return std::nullopt;
    }
    std::string out;
    while (pos_ < text_.size()) {
      const unsigned char ch = static_cast<unsigned char>(text_[pos_++]);
      if (ch == '"') return out;
      if (ch < 0x20) {
        fail("字符串含未转义控制字符");
        return std::nullopt;
      }
      if (ch != '\\') {
        out += static_cast<char>(ch);
        continue;
      }
      if (pos_ >= text_.size()) {
        fail("字符串转义意外结束");
        return std::nullopt;
      }
      const char escaped = text_[pos_++];
      switch (escaped) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          const auto cp = parse_unicode_escape();
          if (!cp) return std::nullopt;
          append_utf8(out, *cp);
          break;
        }
        default:
          fail("非法字符串转义");
          return std::nullopt;
      }
    }
    fail("字符串未闭合");
    return std::nullopt;
  }

  std::optional<std::uint32_t> parse_hex4() {
    if (pos_ + 4 > text_.size()) {
      fail("\\u 转义不完整");
      return std::nullopt;
    }
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
      const char ch = text_[pos_++];
      value <<= 4;
      if (ch >= '0' && ch <= '9') value += static_cast<std::uint32_t>(ch - '0');
      else if (ch >= 'a' && ch <= 'f') value += static_cast<std::uint32_t>(ch - 'a' + 10);
      else if (ch >= 'A' && ch <= 'F') value += static_cast<std::uint32_t>(ch - 'A' + 10);
      else {
        fail("\\u 转义含非十六进制字符");
        return std::nullopt;
      }
    }
    return value;
  }

  std::optional<std::uint32_t> parse_unicode_escape() {
    auto cp = parse_hex4();
    if (!cp) return std::nullopt;
    if (*cp >= 0xD800 && *cp <= 0xDBFF) {
      if (pos_ + 2 > text_.size() || text_[pos_] != '\\' || text_[pos_ + 1] != 'u') {
        fail("UTF-16 代理对不完整");
        return std::nullopt;
      }
      pos_ += 2;
      auto low = parse_hex4();
      if (!low) return std::nullopt;
      if (*low < 0xDC00 || *low > 0xDFFF) {
        fail("UTF-16 低代理非法");
        return std::nullopt;
      }
      return 0x10000 + ((*cp - 0xD800) << 10) + (*low - 0xDC00);
    }
    if (*cp >= 0xDC00 && *cp <= 0xDFFF) {
      fail("孤立的 UTF-16 低代理");
      return std::nullopt;
    }
    return cp;
  }

  std::optional<Json> parse_number() {
    const std::size_t begin = pos_;
    if (text_[pos_] == '-') ++pos_;
    if (pos_ >= text_.size() || !is_digit(text_[pos_])) {
      fail("非法 JSON 数字");
      return std::nullopt;
    }
    if (text_[pos_] == '0') {
      ++pos_;
    } else {
      while (pos_ < text_.size() && is_digit(text_[pos_])) ++pos_;
    }
    if (pos_ < text_.size() && text_[pos_] == '.') {
      ++pos_;
      if (pos_ >= text_.size() || !is_digit(text_[pos_])) {
        fail("非法 JSON 小数");
        return std::nullopt;
      }
      while (pos_ < text_.size() && is_digit(text_[pos_])) ++pos_;
    }
    if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
      ++pos_;
      if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
      if (pos_ >= text_.size() || !is_digit(text_[pos_])) {
        fail("非法 JSON 指数");
        return std::nullopt;
      }
      while (pos_ < text_.size() && is_digit(text_[pos_])) ++pos_;
    }
    double value = 0.0;
    const auto number_text = text_.substr(begin, pos_ - begin);
    const auto parsed = std::from_chars(number_text.data(), number_text.data() + number_text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != number_text.data() + number_text.size()) {
      fail("JSON 数字超出范围");
      return std::nullopt;
    }
    return Json::number(value);
  }

  std::optional<Json> parse_array(int depth) {
    ++pos_;
    Json array = Json::array();
    skip_space();
    if (consume(']')) return array;
    while (true) {
      skip_space();
      auto value = parse_value(depth);
      if (!value) return std::nullopt;
      array.push(std::move(*value));
      skip_space();
      if (consume(']')) return array;
      if (!consume(',')) {
        fail("JSON 数组缺少逗号或右方括号");
        return std::nullopt;
      }
    }
  }

  std::optional<Json> parse_object(int depth) {
    ++pos_;
    Json object = Json::object();
    skip_space();
    if (consume('}')) return object;
    while (true) {
      skip_space();
      if (pos_ >= text_.size() || text_[pos_] != '"') {
        fail("JSON 对象键必须是字符串");
        return std::nullopt;
      }
      auto key = parse_string();
      if (!key) return std::nullopt;
      skip_space();
      if (!consume(':')) {
        fail("JSON 对象缺少冒号");
        return std::nullopt;
      }
      skip_space();
      auto value = parse_value(depth);
      if (!value) return std::nullopt;
      object.set(std::move(*key), std::move(*value));
      skip_space();
      if (consume('}')) return object;
      if (!consume(',')) {
        fail("JSON 对象缺少逗号或右花括号");
        return std::nullopt;
      }
    }
  }

  std::string_view text_;
  std::size_t pos_ = 0;
  std::string* error_ = nullptr;
};

bool iequals_ascii(std::string_view left, std::string_view right) {
  if (left.size() != right.size()) return false;
  for (std::size_t i = 0; i < left.size(); ++i) {
    char a = left[i];
    char b = right[i];
    if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
    if (a != b) return false;
  }
  return true;
}

std::string_view trim_ascii(std::string_view text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r')) ++begin;
  while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r')) --end;
  return text.substr(begin, end - begin);
}

void write_escaped(std::ostream& out, std::string_view text) {
  out.put('"');
  for (const char raw : text) {
    const unsigned char ch = static_cast<unsigned char>(raw);
    switch (ch) {
      case '"': out << "\\\""; break;
      case '\\': out << "\\\\"; break;
      case '\b': out << "\\b"; break;
      case '\f': out << "\\f"; break;
      case '\n': out << "\\n"; break;
      case '\r': out << "\\r"; break;
      case '\t': out << "\\t"; break;
      default:
        if (ch < 0x20) {
          static constexpr char kHex[] = "0123456789abcdef";
          out << "\\u00" << kHex[(ch >> 4) & 0xF] << kHex[ch & 0xF];
        } else {
          out.put(static_cast<char>(ch));
        }
        break;
    }
  }
  out.put('"');
}

void write_value(std::ostream& out, const Json& value) {
  switch (value.kind()) {
    case Json::Kind::Null:
      out << "null";
      break;
    case Json::Kind::Bool:
      out << (value.as_bool() ? "true" : "false");
      break;
    case Json::Kind::Number: {
      const double number = value.as_number();
      if (std::isfinite(number) && std::floor(number) == number &&
          number >= static_cast<double>(std::numeric_limits<std::int64_t>::min()) &&
          number <= static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
        out << static_cast<std::int64_t>(number);
      } else if (std::isfinite(number)) {
        char buffer[64];
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), number);
        out.write(buffer, result.ptr - buffer);
      } else {
        out << "null";
      }
      break;
    }
    case Json::Kind::String:
      write_escaped(out, value.as_string());
      break;
    case Json::Kind::Array: {
      out.put('[');
      bool first = true;
      for (const Json& item : value.items()) {
        if (!first) out.put(',');
        first = false;
        write_value(out, item);
      }
      out.put(']');
      break;
    }
    case Json::Kind::Object: {
      out.put('{');
      bool first = true;
      for (const auto& [key, item] : value.fields()) {
        if (!first) out.put(',');
        first = false;
        write_escaped(out, key);
        out.put(':');
        write_value(out, item);
      }
      out.put('}');
      break;
    }
  }
}

}  // namespace

Json Json::boolean(bool value) {
  Json out;
  out.kind_ = Kind::Bool;
  out.boolean_ = value;
  return out;
}

Json Json::number(double value) {
  Json out;
  out.kind_ = Kind::Number;
  out.number_ = value;
  return out;
}

Json Json::integer(std::int64_t value) { return number(static_cast<double>(value)); }

Json Json::string(std::string value) {
  Json out;
  out.kind_ = Kind::String;
  out.string_ = std::move(value);
  return out;
}

Json Json::array() {
  Json out;
  out.kind_ = Kind::Array;
  return out;
}

Json Json::object() {
  Json out;
  out.kind_ = Kind::Object;
  return out;
}

std::int64_t Json::as_int(std::int64_t fallback) const {
  if (kind_ != Kind::Number) return fallback;
  if (!std::isfinite(number_)) return fallback;
  if (number_ < static_cast<double>(std::numeric_limits<std::int64_t>::min()) ||
      number_ > static_cast<double>(std::numeric_limits<std::int64_t>::max())) {
    return fallback;
  }
  return static_cast<std::int64_t>(number_);
}

const std::string& Json::as_string() const { return kind_ == Kind::String ? string_ : kEmptyString; }

const Json::Array& Json::items() const {
  static const Array empty;
  return kind_ == Kind::Array ? array_ : empty;
}

Json::Array& Json::items() {
  if (kind_ != Kind::Array) {
    kind_ = Kind::Array;
    array_.clear();
  }
  return array_;
}

const Json::Object& Json::fields() const {
  static const Object empty;
  return kind_ == Kind::Object ? object_ : empty;
}

Json::Object& Json::fields() {
  if (kind_ != Kind::Object) {
    kind_ = Kind::Object;
    object_.clear();
  }
  return object_;
}

void Json::set(std::string key, Json value) {
  if (kind_ != Kind::Object) {
    kind_ = Kind::Object;
    object_.clear();
  }
  object_.insert_or_assign(std::move(key), std::move(value));
}

const Json* Json::find(std::string_view key) const {
  if (kind_ != Kind::Object) return nullptr;
  const auto it = object_.find(key);
  return it == object_.end() ? nullptr : &it->second;
}

Json* Json::find(std::string_view key) {
  if (kind_ != Kind::Object) return nullptr;
  const auto it = object_.find(key);
  return it == object_.end() ? nullptr : &it->second;
}

void Json::push(Json value) {
  if (kind_ != Kind::Array) {
    kind_ = Kind::Array;
    array_.clear();
  }
  array_.push_back(std::move(value));
}

std::optional<std::string> Json::string_field(std::string_view key) const {
  const Json* value = find(key);
  if (value == nullptr || !value->is_string()) return std::nullopt;
  return value->as_string();
}

std::int64_t Json::int_field(std::string_view key, std::int64_t fallback) const {
  const Json* value = find(key);
  if (value == nullptr || !value->is_number()) return fallback;
  return value->as_int(fallback);
}

bool Json::bool_field(std::string_view key, bool fallback) const {
  const Json* value = find(key);
  if (value == nullptr || !value->is_bool()) return fallback;
  return value->as_bool();
}

std::optional<Json> parse_json(std::string_view text, std::string* error) {
  if (error != nullptr) error->clear();
  return Parser(text, error).parse();
}

std::string dump_json(const Json& value) {
  std::ostringstream out;
  write_value(out, value);
  return out.str();
}

FrameRead read_frame(std::istream& input) {
  constexpr std::size_t kMaxFrameBytes = 64u * 1024u * 1024u;
  FrameRead result;
  std::string line;
  bool saw_header = false;
  bool header_error = false;
  std::string header_error_message;
  std::optional<std::size_t> content_length;
  while (true) {
    if (!std::getline(input, line)) {
      if (!saw_header && line.empty()) {
        result.status = FrameRead::Status::EndOfInput;
        return result;
      }
      result.status = FrameRead::Status::Error;
      result.message = header_error ? header_error_message : std::string("帧头不完整");
      return result;
    }
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) {
      if (!saw_header) {
        result.status = FrameRead::Status::Error;
        result.message = "缺少 Content-Length 帧头";
        return result;
      }
      break;
    }
    saw_header = true;
    if (header_error) continue;  // 已记录帧头错误：继续读到空行，避免残帧污染下一帧。
    const auto colon = line.find(':');
    if (colon == std::string::npos) {
      header_error = true;
      header_error_message = "畸形帧头：" + line;
      continue;
    }
    const std::string_view key = trim_ascii(std::string_view(line).substr(0, colon));
    const std::string_view value = trim_ascii(std::string_view(line).substr(colon + 1));
    if (!iequals_ascii(key, "Content-Length")) continue;
    std::size_t length = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), length);
    if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) {
      header_error = true;
      header_error_message = "Content-Length 不是合法整数";
      content_length.reset();
      continue;
    }
    if (length > kMaxFrameBytes) {
      header_error = true;
      header_error_message = "Content-Length 超出上限（最大 67108864 字节）";
      content_length.reset();
      continue;
    }
    content_length = length;
  }
  if (header_error) {
    result.status = FrameRead::Status::Error;
    result.message = std::move(header_error_message);
    return result;
  }
  if (!content_length) {
    result.status = FrameRead::Status::Error;
    result.message = "缺少 Content-Length 帧头";
    return result;
  }
  result.payload.resize(*content_length);
  if (*content_length != 0) {
    input.read(result.payload.data(), static_cast<std::streamsize>(*content_length));
    if (static_cast<std::size_t>(input.gcount()) != *content_length) {
      result.status = FrameRead::Status::Error;
      result.message = "帧体长度不足";
      result.payload.clear();
      return result;
    }
  }
  result.status = FrameRead::Status::Ok;
  return result;
}

bool write_frame(std::ostream& output, std::string_view payload) {
  output << "Content-Length: " << payload.size() << "\r\n\r\n";
  output.write(payload.data(), static_cast<std::streamsize>(payload.size()));
  output.flush();
  return static_cast<bool>(output);
}

bool write_frame(std::ostream& output, const Json& message) {
  return write_frame(output, dump_json(message));
}

}  // namespace pl0::lsp
