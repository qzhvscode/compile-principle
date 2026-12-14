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

// 失败的绑定不写入 xref。用途错误已经证明名称可见，从程序和过程头事件
// 还原查询点的作用域，只展示对应声明，保留 reference 为空。
SymId owner_at(const CompileResult& result, std::size_t match) {
  std::vector<SymId> owners{0};
  const Token* last = nullptr;
  for (const auto& event : result.recorded_events) {
    if (event.kind == EventKind::Token && event.token && *event.token < result.tokens.size()) {
      if (*event.token == match) return owners.back();
      last = &result.tokens[*event.token];
    } else if (event.kind == EventKind::Action) {
      const auto action = static_cast<ActionId>(event.id);
      if (action == ActionId::ProcBegin) {
        const auto symbol = std::ranges::find_if(result.symbols, [&](const Symbol& item) {
          return last && last->kind == TokenKind::Ident && item.kind == SymKind::Proc &&
                 same_range(item.decl, last->range);
        });
        owners.push_back(symbol == result.symbols.end() ? kNoSym : symbol->id);
      } else if (action == ActionId::ProcEnd && owners.size() > 1) {
        owners.pop_back();
      }
    }
  }
  return kNoSym;
}

void fill_failed_binding(explain::ExplainReport& report, const CompileResult& result) {
  if (report.symbol || !report.token) return;
  const auto& token = result.tokens.at(*report.token);
  if (token.kind != TokenKind::Ident) return;
  const bool known = std::ranges::any_of(report.diags, [&](const Diag& diag) {
    return same_range(diag.range, token.range) &&
           (diag.code == diag_code::kNotWritable || diag.code == diag_code::kNotCallable ||
            diag.code == diag_code::kNotAValue || diag.code == diag_code::kArgumentMismatch);
  });
  if (!known) return;

  for (auto scope = owner_at(result, *report.token); scope < result.symbols.size();
       scope = result.symbols[scope].scope) {
    const auto symbol = std::ranges::find_if(result.symbols, [&](const Symbol& item) {
      const bool hidden = item.id < result.hidden.size() && result.hidden[item.id];
      return !hidden && item.scope == scope && item.name_id == token.value &&
             item.decl.file == token.range.file && item.decl.end.offset <= token.range.begin.offset;
    });
    if (symbol != result.symbols.end()) {
      report.symbol = symbol_fact(*symbol);
      return;
    }
  }
}

}  // namespace

explain::ExplainReport explain_at(const CompileResult& result, std::uint32_t line, std::uint32_t col,
                                  std::span<const explain::DownstreamRecord> downstream) {
  if (result.profile != Profile::Advanced) {
    throw std::invalid_argument("按位置讲解需要 advanced 档位");
  }
  if (!result.events_recorded) throw std::invalid_argument("按位置讲解需要开启 record_events");

  std::vector<explain::PatchFact> ledger;
  ledger.reserve(result.ledger.size());
  for (const auto& entry : result.ledger) {
    ledger.push_back({entry.seq, std::string(patch_name(entry.op)), entry.proc, entry.inputs,
                      entry.sites, entry.target});
  }

  std::vector<explain::SymbolFact> symbols;
  std::vector<explain::NameBinding> bindings;
  std::vector<std::pair<SymId, explain::ReferenceFact>> references;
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

  const auto tree = explain::build_parse_tree(result.recorded_events, result.tokens);
  const auto ast = explain::build_ast(tree, bindings);
  const auto file = !result.tokens.empty() ? result.tokens.front().range.file
                 : !result.diags.empty() ? result.diags.front().range.file : 0;
  const explain::ExplainInputs inputs{
      result.tokens, result.recorded_events, &tree, &ast, &result.registry,
      result.module ? &*result.module : nullptr, ledger, symbols, references, result.diags, downstream};
  auto report = explain::explain_at(inputs, file, line, col);
  fill_failed_binding(report, result);
  return report;
}

}  // namespace pl0::pipeline
