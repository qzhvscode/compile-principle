#pragma once

#include <cstdint>
#include <iosfwd>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pl0::lsp {

/// 零依赖 JSON 值。LSP 只需 null/bool/number/string/array/object 六种类型。
class Json {
 public:
  enum class Kind { Null, Bool, Number, String, Array, Object };
  using Array = std::vector<Json>;
  using Object = std::map<std::string, Json, std::less<>>;

  Json() = default;

  static Json null() { return Json{}; }
  static Json boolean(bool value);
  static Json number(double value);
  static Json integer(std::int64_t value);
  static Json string(std::string value);
  static Json array();
  static Json object();

  Kind kind() const { return kind_; }
  bool is_null() const { return kind_ == Kind::Null; }
  bool is_bool() const { return kind_ == Kind::Bool; }
  bool is_number() const { return kind_ == Kind::Number; }
  bool is_string() const { return kind_ == Kind::String; }
  bool is_array() const { return kind_ == Kind::Array; }
  bool is_object() const { return kind_ == Kind::Object; }

  bool as_bool(bool fallback = false) const { return kind_ == Kind::Bool ? boolean_ : fallback; }
  double as_number(double fallback = 0.0) const { return kind_ == Kind::Number ? number_ : fallback; }
  std::int64_t as_int(std::int64_t fallback = 0) const;
  const std::string& as_string() const;
  const Array& items() const;
  Array& items();
  const Object& fields() const;
  Object& fields();

  void set(std::string key, Json value);
  const Json* find(std::string_view key) const;
  Json* find(std::string_view key);
  void push(Json value);

  std::optional<std::string> string_field(std::string_view key) const;
  std::int64_t int_field(std::string_view key, std::int64_t fallback = 0) const;
  bool bool_field(std::string_view key, bool fallback = false) const;

 private:
  Kind kind_ = Kind::Null;
  bool boolean_ = false;
  double number_ = 0.0;
  std::string string_;
  Array array_;
  Object object_;
};

std::optional<Json> parse_json(std::string_view text, std::string* error = nullptr);
std::string dump_json(const Json& value);

struct FrameRead {
  enum class Status { Ok, EndOfInput, Error };
  Status status = Status::EndOfInput;
  std::string message;
  std::string payload;
};

/// 读取一帧 `Content-Length: N\r\n\r\n<N 字节 UTF-8 JSON>`。
FrameRead read_frame(std::istream& input);
bool write_frame(std::ostream& output, const Json& message);
bool write_frame(std::ostream& output, std::string_view payload);

}  // namespace pl0::lsp
