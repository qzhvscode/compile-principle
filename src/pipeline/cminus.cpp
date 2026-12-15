#include "cminus.hpp"

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "../cminus/event_check.hpp"
#include "../cminus/lexer.hpp"
#include "../cminus/parser.hpp"
#include "../cminus/translator.hpp"
#include "../lex/name_table.hpp"

namespace pl0::pipeline {
namespace {

class CollectedDiags final : public DiagSink {
 public:
  explicit CollectedDiags(std::vector<Diag>& diags) : diags_(diags) {}
  void report(Diag diag) override { diags_.push_back(std::move(diag)); }

 private:
  std::vector<Diag>& diags_;
};

/// 拦截每个匹配的 Token 事件并先登记到共享 ProvRegistry，
/// 保证 result.tokens 中的 token.prov 与 CMinusTranslator 溯源图节点完全一致。
class TokenRegistrar final : public EventSink {
 public:
  TokenRegistrar(explain::ProvRegistry& registry, std::vector<Token>& tokens, EventSink& primary,
                 EventSink* secondary)
      : registry_(registry), tokens_(tokens), primary_(primary), secondary_(secondary) {}

  void on_event(const Event& event) override {
    if (event.kind == EventKind::Token && event.token) {
      Token copy = *event.token;
      copy.prov = registry_.add(Stage::Token, copy.range);
      tokens_.push_back(copy);
      Event forwarded = event;
      forwarded.token = &tokens_.back();
      forwarded.prov = copy.prov;
      if (secondary_) secondary_->on_event(forwarded);
      primary_.on_event(forwarded);
      return;
    }
    if (secondary_) secondary_->on_event(event);
    primary_.on_event(event);
  }

 private:
  explain::ProvRegistry& registry_;
  std::vector<Token>& tokens_;
  EventSink& primary_;
  EventSink* secondary_;
};

std::string_view patch_name(ir::PatchOp op) {
  switch (op) {
    case ir::PatchOp::MakeList: return "makelist";
    case ir::PatchOp::Merge: return "merge";
    case ir::PatchOp::Backpatch: return "backpatch";
  }
  throw std::logic_error("未知回填操作");
}

explain::SymbolFact to_symbol_fact(const Symbol& symbol) {
  const bool has_offset = symbol.kind == SymKind::Var || symbol.kind == SymKind::Param ||
                          symbol.kind == SymKind::RefParam || symbol.kind == SymKind::Array;
  return {symbol.id,
          symbol.name,
          symbol.kind,
          symbol.level,
          has_offset ? std::optional{symbol.offset} : std::nullopt,
          symbol.kind == SymKind::Const ? std::optional{symbol.value} : std::nullopt,
          symbol.decl,
          symbol.use};
}

}  // namespace

CompileResult compile_cminus(std::string_view source, const CompileOptions& options) {
  CompileResult result;
  result.profile = options.profile;

  NameTable names;
  CollectedDiags diags(result.diags);
  cminus::CMinusTranslator translator(names, diags, result.registry);
  std::optional<cminus::EventCheck> checker;
  if (options.validate_events) checker.emplace();

  TokenRegistrar registrar(result.registry, result.tokens, translator,
                           checker ? &*checker : nullptr);
  cminus::CMinusLexer lexer(source, names, translator.diagnostics(), options.file);
  cminus::CMinusParser parser;
  parser.parse(lexer, registrar, translator.diagnostics());

  auto translation = translator.finish();
  result.executable = translation.executable;
  result.module = std::move(translation.module);
  result.sources = translator.sources();
  result.ledger = translator.ledger();
  result.symbols = translator.sema().symbols();
  result.hidden.assign(result.symbols.size(), false);
  if (checker) {
    for (const auto& v : checker->finish()) {
      result.violations.push_back({0, v.range, v.message});
    }
  }
  return result;
}

explain::ExplainReport explain_cminus_at(const CompileResult& result, std::uint32_t line,
                                         std::uint32_t col,
                                         std::span<const explain::DownstreamRecord> downstream) {
  std::vector<explain::PatchFact> ledger;
  ledger.reserve(result.ledger.size());
  for (const auto& entry : result.ledger) {
    ledger.push_back({entry.seq, std::string(patch_name(entry.op)), entry.proc, entry.inputs,
                      entry.sites, entry.target});
  }

  std::vector<explain::SymbolFact> symbols;
  symbols.reserve(result.symbols.size());
  for (const auto& item : result.symbols) {
    symbols.push_back(to_symbol_fact(item));
  }

  const std::uint32_t file = !result.tokens.empty()  ? result.tokens.front().range.file
                             : !result.diags.empty() ? result.diags.front().range.file
                                                     : 0;

  const explain::ExplainInputs inputs{
      result.tokens,
      {},
      nullptr,
      nullptr,
      &result.registry,
      result.module ? &*result.module : nullptr,
      ledger,
      symbols,
      {},
      result.diags,
      downstream,
  };
  return explain::ExplainIndex(inputs).explain_at(file, line, col);
}

}  // namespace pl0::pipeline
