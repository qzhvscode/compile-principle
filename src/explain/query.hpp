#pragma once

#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "pl0/diag.hpp"
#include "pl0/profile.hpp"
#include "pl0/quad.hpp"
#include "prov_registry.hpp"
#include "syntax_tree.hpp"

namespace pl0::explain {

struct PatchFact {
  std::size_t seq = 0;
  std::string op;
  SymId proc = kNoSym;
  std::vector<std::vector<std::uint32_t>> inputs;
  std::vector<std::uint32_t> sites;
  std::optional<std::uint32_t> target;
};

struct SymbolFact {
  SymId id = kNoSym;
  std::string name;
  SymKind kind = SymKind::Var;
  std::int32_t level = 0;
  std::optional<std::int32_t> offset;
  std::optional<std::int64_t> value;
  SourceRange decl;
  Usage use;
};

struct ReferenceFact {
  SourceRange range;
  std::string use;
  std::int32_t level_diff = 0;
  ProvId prov = kNoProv;
};

struct DownstreamRecord {
  Stage stage = Stage::PCode;
  std::uint32_t index = 0;
  std::string text;
  ProvId quad_prov = kNoProv;
  std::optional<std::uint32_t> line;
  bool from_registry = false;
};

struct ExplainInputs {
  std::span<const Token> tokens;
  std::span<const RecordedEvent> events;
  const ParseTree* tree = nullptr;
  const Ast* ast = nullptr;
  const ProvRegistry* registry = nullptr;
  const Module* module = nullptr;
  std::span<const PatchFact> ledger;
  std::span<const SymbolFact> symbols;
  std::span<const std::pair<SymId, ReferenceFact>> references;
  std::span<const Diag> diags;
  std::span<const DownstreamRecord> downstream;
};

struct QuadFact {
  SymId proc = kNoSym;
  std::uint32_t index = 0;
  std::string text;
  ProvId prov = kNoProv;
  std::string relation;
  std::vector<std::size_t> patches;
};

struct ExplainReport {
  SourcePos query;
  std::optional<std::size_t> token;
  std::vector<std::pair<NontermId, SourceRange>> syntax_path;
  std::vector<SyntaxId> ast_path;
  std::optional<SymbolFact> symbol;
  std::optional<ReferenceFact> reference;
  std::vector<QuadFact> quads;
  std::vector<DownstreamRecord> downstream;
  std::vector<Diag> diags;
  std::vector<std::string> notes;
};

/// 保留 inputs 的只读引用。查询期间其引用的数据必须保持不变。
class ExplainIndex {
 public:
  explicit ExplainIndex(ExplainInputs inputs);
  ExplainReport explain_at(std::uint32_t file, std::uint32_t line, std::uint32_t col) const;

 private:
  std::vector<ProvId> roots(std::span<const ProvId> seeds) const;
  struct IndexedQuad {
    QuadFact fact;
    std::optional<SourceRange> range;
  };
  ExplainInputs inputs_;
  std::vector<IndexedQuad> quads_;
  std::vector<std::vector<ProvId>> edges_;
};

ExplainReport explain_at(const ExplainInputs& inputs, std::uint32_t file,
                         std::uint32_t line, std::uint32_t col);
std::string explain_text(const ExplainReport& report);
std::string explain_json(const ExplainReport& report, Profile profile = Profile::Advanced);

}  // namespace pl0::explain
