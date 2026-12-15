#pragma once

#include <string_view>

#include "../lex/name_table.hpp"
#include "pl0/diag.hpp"
#include "pl0/token.hpp"

namespace pl0::cminus {

class CMinusLexer {
 public:
  CMinusLexer(std::string_view source, NameTable& names, DiagSink& diagnostics,
              std::uint32_t file = 0);
  Token next();

 private:
  enum class State { Start, Identifier, Integer, Slash, Comment, CommentStar };
  char peek() const noexcept;
  char consume() noexcept;
  bool ended() const noexcept { return position_.offset == source_.size(); }
  Token token(TokenKind kind, SourcePos begin, std::int64_t value = 0) const;
  void diagnose(DiagCode code, SourcePos begin, SourcePos end, std::string_view message);

  std::string_view source_;
  NameTable& names_;
  DiagSink& diagnostics_;
  std::uint32_t file_;
  SourcePos position_;
};

}  // namespace pl0::cminus
