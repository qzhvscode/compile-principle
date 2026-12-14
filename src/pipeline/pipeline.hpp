#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "../explain/event_tools.hpp"
#include "../explain/prov_registry.hpp"
#include "../ir/quad_builder.hpp"
#include "../sema/symbol_table.hpp"
#include "pl0/profile.hpp"

namespace pl0::pipeline {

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

struct CompileOptions {
  Profile profile = Profile::Basic;
  std::uint32_t file = 0;
  bool record_events = false;
  bool validate_events = false;
};

using explain::RecordedEvent;

struct CompileResult {
  Profile profile = Profile::Basic;
  bool executable = false;
  std::optional<Module> module;
  std::vector<Diag> diags;
  explain::ProvRegistry registry;
  std::map<ProvId, SourceRange> sources;
  std::vector<ir::PatchEntry> ledger;
  std::vector<Symbol> symbols;
  std::vector<XrefEntry> xref;
  std::vector<bool> hidden;
  std::string events_text;
  std::vector<RecordedEvent> recorded_events;
  std::vector<explain::EventViolation> violations;
};

CompileResult compile_source(std::string_view source, ParserEngine& parser,
                             const CompileOptions& options = {});

}  // namespace pl0::pipeline
