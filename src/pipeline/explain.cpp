#include "explain.hpp"

#include <algorithm>
#include <stdexcept>

namespace pl0::pipeline {
namespace {

bool same_range(SourceRange a, SourceRange b) {
  return a.file == b.file && a.begin.offset == b.begin.offset && a.end.offset == b.end.offset;
}

std::string_view patch_name(ir::PatchOp op) {
  switch (op) {
    case ir::PatchOp::MakeList: return "makelist";
    case ir::PatchOp::Merge: return "merge";
    case ir::PatchOp::Backpatch: return "backpatch";
  }
  throw std::logic_error("未知回填操作");
}

std::string_view use_name(RefUse use) {
  switch (use) {
    case RefUse::Read: return "read";
    case RefUse::Write: return "write";
    case RefUse::Call: return "call";
  }
  throw std::logic_error("未知引用用途");
}

explain::SymbolFact symbol_fact(const Symbol& symbol) {
  const bool has_offset = symbol.kind == SymKind::Var || symbol.kind == SymKind::Param ||
                          symbol.kind == SymKind::RefParam || symbol.kind == SymKind::Array;
  return {symbol.id, symbol.name, symbol.kind, symbol.level,
          has_offset ? std::optional{symbol.offset} : std::nullopt,
          symbol.kind == SymKind::Const ? std::optional{symbol.value} : std::nullopt,
          symbol.decl, symbol.use};
}

void fill_failed_binding(explain::ExplainReport& report, const CompileResult& result) {
  if (report.symbol || !report.token) return;
  const auto& token = result.tokens.at(*report.token);
  const auto it = std::ranges::find_if(result.failed_bindings, [&](const FailedBinding& binding) {
    return same_range(binding.range, token.range);
  });
  if (it != result.failed_bindings.end() && it->sym < result.symbols.size()) {
    report.symbol = symbol_fact(result.symbols[it->sym]);
  }
}

}  // namespace

struct ExplainIndex::Impl {
  const CompileResult& result;
  explain::ParseTree owned_tree;
  const explain::ParseTree* tree;
  explain::Ast ast;
  std::vector<explain::PatchFact> ledger;
  std::vector<explain::SymbolFact> symbols;
  std::vector<std::pair<SymId, explain::ReferenceFact>> references;
  std::vector<explain::DownstreamRecord> downstream;
  std::optional<explain::ExplainIndex> index;
  std::uint32_t file;

  Impl(const CompileResult& compiled, std::span<const explain::DownstreamRecord> records)
      : result(compiled),
        tree(result.parse_tree ? &*result.parse_tree : &owned_tree),
        downstream(records.begin(), records.end()),
        file(!result.tokens.empty() ? result.tokens.front().range.file
             : !result.diags.empty() ? result.diags.front().range.file : 0) {
    if (!result.parse_tree) owned_tree = explain::build_parse_tree(result.recorded_events, result.tokens);

    ledger.reserve(result.ledger.size());
    for (const auto& entry : result.ledger) {
      ledger.push_back({entry.seq, std::string(patch_name(entry.op)), entry.proc, entry.inputs,
                        entry.sites, entry.target});
    }

    std::vector<explain::NameBinding> bindings;
    symbols.reserve(result.symbols.size());
    for (const auto& item : result.symbols) {
      symbols.push_back(symbol_fact(item));
      if (item.name_id != kNoName) bindings.push_back({item.decl, item.id});
    }
    for (const auto& entry : result.xref) {
      for (const auto& ref : entry.references) {
        references.emplace_back(entry.symbol, explain::ReferenceFact{
            ref.range, std::string(use_name(ref.use)), ref.level_diff, ref.prov});
        bindings.push_back({ref.range, entry.symbol});
      }
    }

    ast = explain::build_ast(*tree, bindings);
    index.emplace(explain::ExplainInputs{
        result.tokens, result.recorded_events, tree, &ast, &result.registry,
        result.module ? &*result.module : nullptr, ledger, symbols, references, result.diags, downstream});
  }
};

ExplainIndex::ExplainIndex(const CompileResult& result,
                           std::span<const explain::DownstreamRecord> downstream) {
  if (result.profile != Profile::Advanced) {
    throw std::invalid_argument("按位置讲解需要 advanced 档位");
  }
  if (!result.events_recorded) throw std::invalid_argument("按位置讲解需要开启 record_events");
  impl_ = std::make_unique<Impl>(result, downstream);
}

ExplainIndex::~ExplainIndex() = default;

const explain::ParseTree& ExplainIndex::tree() const noexcept { return *impl_->tree; }

explain::ExplainReport ExplainIndex::explain_at(std::uint32_t line, std::uint32_t col) const {
  auto report = impl_->index->explain_at(impl_->file, line, col);
  fill_failed_binding(report, impl_->result);
  return report;
}

explain::ExplainReport explain_at(const CompileResult& result, std::uint32_t line, std::uint32_t col,
                                  std::span<const explain::DownstreamRecord> downstream) {
  return ExplainIndex(result, downstream).explain_at(line, col);
}

}  // namespace pl0::pipeline
