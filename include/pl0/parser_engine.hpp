#pragma once

#include "pl0/diag.hpp"
#include "pl0/event.hpp"
#include "pl0/token.hpp"

namespace pl0 {

class TokenStream {
 public:
  virtual ~TokenStream() = default;
  virtual Token next() = 0;
};

/// 契约 §4 草案。引擎保留原始 Token 的范围和溯源号。
class ParserEngine {
 public:
  virtual ~ParserEngine() = default;
  virtual void parse(TokenStream& tokens, EventSink& sink, DiagSink& diags) = 0;
};

}  // namespace pl0
