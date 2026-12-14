#include "sema_json.hpp"

#include <stdexcept>

#include "../explain/json_text.hpp"

namespace pl0::sema {
namespace {

using namespace explain::json_text;

std::string_view kind_name(SymKind kind) {
  switch (kind) {
    case SymKind::Const: return "Const";
    case SymKind::Var: return "Var";
    case SymKind::Param: return "Param";
    case SymKind::RefParam: return "RefParam";
    case SymKind::Proc: return "Proc";
    case SymKind::Func: return "Func";
    case SymKind::Array: return "Array";
  }
  throw std::invalid_argument("未知符号种类");
}

std::string_view use_name(RefUse use) {
  switch (use) {
    case RefUse::Read: return "read";
    case RefUse::Write: return "write";
    case RefUse::Call: return "call";
  }
  throw std::invalid_argument("未知引用用途");
}

void write_array(std::ostream& out, const Symbol& symbol) {
  if (symbol.kind != SymKind::Array) {
    out << "null";
    return;
  }
  out << "{\"dimensions\":[";
  for (std::size_t i = 0; i < symbol.array.dimensions.size(); ++i) {
    if (i != 0) out << ',';
    const auto& dimension = symbol.array.dimensions[i];
    out << "{\"lower\":" << dimension.lower << ",\"upper\":" << dimension.upper << '}';
  }
  out << "],\"element_size\":" << symbol.array.element_size << '}';
}

void write_symbol(std::ostream& out, const Symbol& symbol, bool hidden) {
  const auto kind = symbol.kind;
  const bool procedure = kind == SymKind::Proc || kind == SymKind::Func;
  const bool has_offset = kind == SymKind::Var || kind == SymKind::Param ||
                          kind == SymKind::RefParam || kind == SymKind::Array;

  out << "{\"id\":" << symbol.id << ",\"name_id\":";
  write_nullable(out, symbol.name_id == kNoName ? std::nullopt : std::optional{symbol.name_id});
  out << ",\"name\":";
  write_string(out, symbol.name);
  out << ",\"kind\":\"" << kind_name(kind) << "\",\"scope\":";
  write_nullable(out, symbol.scope == kNoSym ? std::nullopt : std::optional{symbol.scope});
  out << ",\"level\":" << symbol.level << ",\"offset\":";
  write_nullable(out, has_offset ? std::optional{symbol.offset} : std::nullopt);
  out << ",\"value\":";
  write_nullable(out, kind == SymKind::Const ? std::optional{symbol.value} : std::nullopt);
  out << ",\"entry\":";
  write_nullable(out, procedure && symbol.entry >= 0 ? std::optional{symbol.entry} : std::nullopt);
  out << ",\"frame_size\":";
  write_nullable(out, procedure && symbol.frame_size > 0 ? std::optional{symbol.frame_size}
                                                          : std::nullopt);
  out << ",\"params\":[";
  if (procedure) {
    for (std::size_t i = 0; i < symbol.params.size(); ++i) {
      if (i != 0) out << ',';
      out << symbol.params[i];
    }
  }
  out << "],\"use\":{\"references\":" << symbol.use.references << ",\"reads\":" << symbol.use.reads
      << ",\"calls\":" << symbol.use.calls << ",\"assigned\":" << std::boolalpha
      << symbol.use.assigned << "},\"array\":";
  write_array(out, symbol);
  out << ",\"decl\":";
  write_range(out, symbol.decl);
  out << ",\"prov\":" << symbol.prov << ",\"hidden\":" << hidden << '}';
}

}  // namespace

std::string symtab_json(const SymbolTable& table) {
  const auto symbols = table.symbols();
  std::vector<bool> hidden;
  hidden.reserve(symbols.size());
  for (const auto& symbol : symbols) hidden.push_back(table.hidden(symbol.id));
  return symtab_json(symbols, hidden);
}

std::string symtab_json(std::span<const Symbol> symbols, const std::vector<bool>& hidden) {
  if (symbols.size() != hidden.size()) throw std::invalid_argument("符号归档与隐藏标记长度不一致");
  auto out = stream();
  out << '[';
  for (std::size_t i = 0; i < symbols.size(); ++i) {
    if (i != 0) out << ',';
    write_symbol(out, symbols[i], hidden[i]);
  }
  out << ']';
  return out.str();
}

std::string xref_json(std::span<const XrefEntry> xref) {
  auto out = stream();
  out << '[';
  for (std::size_t i = 0; i < xref.size(); ++i) {
    if (i != 0) out << ',';
    const auto& entry = xref[i];
    out << "{\"symbol\":" << entry.symbol << ",\"name_id\":" << entry.name_id << ",\"name\":";
    write_string(out, entry.name);
    out << ",\"kind\":\"" << kind_name(entry.kind) << "\",\"level\":" << entry.level
        << ",\"offset\":";
    write_nullable(out, entry.offset);
    out << ",\"decl\":";
    write_range(out, entry.decl);
    out << ",\"prov\":" << entry.prov << ",\"references\":[";
    for (std::size_t j = 0; j < entry.references.size(); ++j) {
      if (j != 0) out << ',';
      const auto& ref = entry.references[j];
      out << "{\"range\":";
      write_range(out, ref.range);
      out << ",\"prov\":" << ref.prov << ",\"use\":\"" << use_name(ref.use)
          << "\",\"level_diff\":" << ref.level_diff << '}';
    }
    out << "]}";
  }
  out << ']';
  return out.str();
}

}  // namespace pl0::sema
