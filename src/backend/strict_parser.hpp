#pragma once

#include <vector>

#include "pl0/parser_engine.hpp"

namespace pl0::backend {

// 独立后端的严格文法入口。产生式和动作都取自公共事件表。
class StrictParser final : public ParserEngine {
 public:
  explicit StrictParser(std::vector<Token>* scanned = nullptr) : scanned_(scanned) {}
  void parse(TokenStream& stream, EventSink& sink, DiagSink& diags) override;

 private:
  std::vector<Token>* scanned_;
};

}  // namespace pl0::backend
