#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "../explain/event_tools.hpp"
#include "../explain/prov_registry.hpp"
#include "../ir/bottom_up.hpp"
#include "../sema/symbol_table.hpp"
#include "pl0/parser_engine.hpp"
#include "pl0/profile.hpp"

namespace pl0::pipeline {

using pl0::ParserEngine;
using pl0::TokenStream;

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
  std::vector<FailedBinding> failed_bindings;
  std::vector<bool> hidden;
  bool events_recorded = false;
  std::string events_text;
  std::vector<RecordedEvent> recorded_events;
  std::vector<Token> tokens;  ///< 按扫描下标保存，供语法视图关联
  std::vector<explain::EventViolation> violations;
  bool bottom_up_equal = false;
  std::vector<ir::PatchEntry> bottom_up_ledger;
  std::vector<ir::Reduction> reductions;
  std::optional<explain::AttributeGraph> attribute_graph;
  std::optional<explain::ParseTree> parse_tree;
};

/// 两条路径均有产物时回填对拍标志，差异写入 violations。
void record_ir_comparison(CompileResult& result, const Module& reduced);

CompileResult compile_source(std::string_view source, ParserEngine& parser,
                             const CompileOptions& options = {});

}  // namespace pl0::pipeline
