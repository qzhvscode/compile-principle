#pragma once

#include <vector>

#include "lexer.hpp"
#include "pl0/cminus_event.hpp"

namespace pl0::cminus {

class BnfCoverage;

class CMinusParser {
 public:
  explicit CMinusParser(std::vector<Token>* scanned = nullptr, BnfCoverage* coverage = nullptr)
      : scanned_(scanned), coverage_(coverage) {}
  void parse(CMinusLexer& lexer, EventSink& events, DiagSink& diagnostics);

 private:
  std::vector<Token>* scanned_;
  BnfCoverage* coverage_;
};

}  // namespace pl0::cminus
