#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "name_table.hpp"
#include "pl0/diag.hpp"
#include "pl0/token.hpp"

namespace pl0 {

/// 关键字表：词面是关键字就返回种别码，否则 std::nullopt。
/// 手写词法器与表驱动词法器（dfa_lexer）共用这一张表，避免两份关键字表漂移。
std::optional<TokenKind> keyword_kind(std::string_view word) noexcept;

/// 严格模式 DFA。源文本缓冲区、名字表和诊断接收器由调用方持有。
class Lexer {
 public:
  Lexer(std::string_view source, NameTable& names, DiagSink& diagnostics, std::uint32_t file = 0);

  /// 消费到下一个单词，错误同步上报，可重复调用到同一个零宽 EOF。
  Token next();

 private:
  char peek(std::size_t ahead = 0) const noexcept;
  bool at_end() const noexcept { return position_.offset == source_.size(); }
  void advance(std::uint32_t bytes = 1) noexcept;
  void skip_whitespace() noexcept;
  void skip_invalid();
  Token scan_word();
  Token scan_integer();
  Token make_token(TokenKind kind, SourcePos begin, std::int64_t value = 0) const;
  void report(DiagCode code, SourcePos begin, const char* message);

  std::string_view source_;
  NameTable& names_;
  DiagSink& diagnostics_;
  std::uint32_t file_;
  SourcePos position_{};
};

}  // namespace pl0
