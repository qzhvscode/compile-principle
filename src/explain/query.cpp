#include "query.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <ranges>
#include <tuple>

#include "diag_catalog.hpp"
#include "json_text.hpp"

namespace pl0::explain {
namespace {

using Coordinate = std::pair<std::uint32_t, std::uint32_t>;

Coordinate at(SourcePos position) { return {position.line, position.col}; }

bool contains(SourceRange range, std::uint32_t file, Coordinate point) {
  return range.file == file && at(range.begin) <= point && point < at(range.end);
}

bool same_range(SourceRange left, SourceRange right) {
  return left.file == right.file && at(left.begin) == at(right.begin) &&
         at(left.end) == at(right.end) && left.begin.offset == right.begin.offset &&
         left.end.offset == right.end.offset;
}

bool diagnostic_at(SourceRange diag, std::uint32_t file, Coordinate point,
                   const Token* token) {
  if (diag.file != file) return false;
  const auto begin = at(diag.begin);
  const auto end = at(diag.end);
  if (begin == end) return point == begin || (token && contains(token->range, file, begin));
  return contains(diag, file, point) ||
         (token && begin < at(token->range.end) && at(token->range.begin) < end);
}

void locate_token(ExplainReport& report, std::span<const Token> tokens, std::uint32_t file) {
  const auto point = at(report.query);
  if (point.first == 0 || point.second == 0) return;
  std::optional<SourcePos> eof;
  std::optional<std::size_t> left;
  std::optional<SourcePos> right;
  for (std::size_t i = 0; i < tokens.size(); ++i) {
    const auto& token = tokens[i];
    const auto& range = token.range;
    if (range.file != file) continue;
    if (token.kind == TokenKind::Eof) {
      eof = range.begin;
      continue;
    }
    if (contains(range, file, point)) {
      report.token = i;
      break;
    }
    if (range.end.line == point.first && range.end.col <= point.second &&
        (!left || range.end.col > tokens[*left].range.end.col)) {
      left = i;
    }
    if (range.begin.line == point.first && range.begin.col > point.second &&
        (!right || range.begin.col < right->col)) {
      right = range.begin;
    }
  }
  if (!report.token && eof && point > at(*eof)) return;
  if (!report.token && left) {
    report.token = left;
    report.notes.emplace_back("按左侧最近单词解释");
  }

  std::optional<SourcePos> anchor = right;
  if (report.token) {
    const auto& range = tokens[*report.token].range;
    if (range.begin.line == point.first) anchor = range.begin;
    else if (range.end.line == point.first) anchor = range.end;
  } else if (!right && eof && eof->line == point.first) {
    anchor = eof;
  }
  if (anchor) {
    const auto offset = static_cast<std::int64_t>(anchor->offset) + point.second - anchor->col;
    if (offset >= 0 && offset <= std::numeric_limits<std::uint32_t>::max()) {
      report.query.offset = static_cast<std::uint32_t>(offset);
    }
  }
}

std::vector<std::pair<NontermId, SourceRange>> syntax_path(
    std::span<const RecordedEvent> events, std::size_t token) {
  using Rule = std::pair<NontermId, SourceRange>;
  std::vector<Rule> frames;
  std::vector<std::size_t> active;
  std::vector<std::size_t> path;
  for (const auto& event : events) {
    if (event.kind == EventKind::Enter) {
      active.push_back(frames.size());
      frames.emplace_back(static_cast<NontermId>(event.id), event.range);
    } else if (event.kind == EventKind::Token) {
      if (!active.empty()) frames[active.back()].second.end = event.range.end;
      if (event.token == token) path = active;
    } else if (event.kind == EventKind::Exit && !active.empty()) {
      const auto id = static_cast<NontermId>(event.id);
      const auto close = std::ranges::find_if(active | std::views::reverse,
          [&](std::size_t i) { return frames[i].first == id; });
      if (close == active.rend()) continue;
      const auto outer = static_cast<std::size_t>(close.base() - active.begin() - 1);
      for (std::size_t i = outer; i < active.size(); ++i) {
        frames[active[i]].second.end = event.range.end;
      }
      active.resize(outer);
      if (!active.empty()) frames[active.back()].second.end = event.range.end;
    }
  }
  // 缺少 Exit 的恢复流中，父规则仍覆盖所有已经消费的子规则。
  for (std::size_t i = active.size(); i > 1; --i) {
    auto& parent_end = frames[active[i - 2]].second.end;
    const auto child_end = frames[active[i - 1]].second.end;
    if (at(parent_end) < at(child_end)) parent_end = child_end;
  }
  std::vector<Rule> result;
  for (const auto i : path) result.push_back(frames[i]);
  return result;
}

std::optional<SourceRange> collect_ast(ExplainReport& report, const Ast& ast,
                                       std::uint32_t file, Coordinate point) {
  std::optional<SourceRange> statement;
  auto node = std::ranges::find_if(ast, [&](const AstNode& item) {
    return !item.parent && contains(item.range, file, point);
  });
  while (node != ast.end()) {
    report.ast_path.push_back(node->id);
    if (node->kind >= AstKind::Compound && node->kind <= AstKind::Write) statement = node->range;
    const auto child = std::ranges::find_if(node->children, [&](SyntaxId id) {
      return id < ast.size() && contains(ast[id].range, file, point);
    });
    if (child == node->children.end()) break;
    node = ast.begin() + static_cast<std::ptrdiff_t>(*child);
  }
  return statement;
}

void collect_symbol(ExplainReport& report, const ExplainInputs& in, const Token& token) {
  if (token.kind != TokenKind::Ident) return;
  const auto declaration = std::ranges::find_if(in.symbols, [&](const SymbolFact& symbol) {
    return same_range(symbol.decl, token.range);
  });
  if (declaration != in.symbols.end()) {
    report.symbol = *declaration;
    return;
  }
  for (const auto& [id, reference] : in.references) {
    if (!same_range(reference.range, token.range)) continue;
    const auto symbol = std::ranges::find(in.symbols, id, &SymbolFact::id);
    if (symbol != in.symbols.end()) {
      report.symbol = *symbol;
      report.reference = reference;
    }
    return;
  }
}

std::string_view quad_name(QOp op) {
  constexpr std::array names{"Add",      "Sub",      "Mul",      "Div",      "Mod",
                             "Neg",      "Odd",      "Assign",   "Jmp",      "JEq",
                             "JNe",      "JLt",      "JLe",      "JGt",      "JGe",
                             "Jz",       "Label",    "Param",    "Call",     "Ret",
                             "Enter",    "Read",     "Write",    "Nop",      "RetVal",
                             "LoadIdx",  "StoreIdx", "AddrOf",   "LoadInd",  "StoreInd"};
  const auto index = static_cast<std::size_t>(op);
  return index < names.size() ? names[index] : "?";
}

std::string operand_text(Operand operand) {
  const auto digits = std::to_string(operand.value);
  switch (operand.kind) {
    case Operand::Kind::None: return "-";
    case Operand::Kind::Const:
    case Operand::Kind::QuadIndex: return digits;
    case Operand::Kind::Sym: return "s" + digits;
    case Operand::Kind::Temp: return "t" + digits;
    case Operand::Kind::Label: return "L" + digits;
  }
  return "?";
}

std::string quad_text(const Quad& quad) {
  return "(" + std::string(quad_name(quad.op)) + ", " + operand_text(quad.a1) + ", " +
         operand_text(quad.a2) + ", " + operand_text(quad.res) + ")";
}

bool touches(const PatchFact& patch, std::uint32_t index) {
  const auto has_index = [index](const auto& values) {
    return std::ranges::find(values, index) != values.end();
  };
  return has_index(patch.sites) || std::ranges::any_of(patch.inputs, has_index);
}

bool in_statement(SourceRange source, SourceRange statement) {
  // 语义动作通常是零宽范围，允许与语句的右边界重合。
  return statement.file == source.file && at(statement.begin) <= at(source.begin) &&
         at(source.end) <= at(statement.end);
}

bool downstream_stage(Stage stage) { return stage == Stage::PCode || stage == Stage::Run; }

void collect_downstream(ExplainReport& report, const ExplainInputs& in,
                         std::span<const ProvId> seeds, std::span<const ProvId> owners) {
  std::map<std::tuple<Stage, std::uint32_t, bool>, DownstreamRecord> selected;
  for (const auto& record : in.downstream) {
    if (downstream_stage(record.stage) && std::ranges::find(seeds, record.quad_prov) != seeds.end()) {
      selected.try_emplace({record.stage, record.index, record.from_registry}, record);
    }
  }
  if (in.registry && !seeds.empty()) {
    for (const auto& record : in.registry->records()) {
      const auto origin = owners[record.id];
      if (!downstream_stage(record.stage) || origin == kNoProv) continue;
      const auto range = in.registry->source_of(record.id);
      selected.try_emplace({record.stage, record.id, true},
                           DownstreamRecord{record.stage, record.id, std::string(stage_name(record.stage)),
                                            origin, range ? std::optional{range->begin.line} : std::nullopt,
                                            true});
    }
  }
  for (auto& entry : selected) report.downstream.push_back(std::move(entry.second));
}

std::string_view symbol_name(SymKind kind) {
  constexpr std::array names{"Const", "Var", "Param", "RefParam", "Proc", "Func", "Array"};
  const auto index = static_cast<std::size_t>(kind);
  return index < names.size() ? names[index] : "?";
}

void write_position(std::ostream& out, SourcePos pos) { out << pos.line << ':' << pos.col; }

void write_range_text(std::ostream& out, SourceRange range) {
  write_position(out, range.begin);
  out << '-';
  write_position(out, range.end);
}

template <typename Range, typename Write>
void array_json(std::ostream& out, const Range& range, Write write) {
  out << '[';
  bool first = true;
  for (const auto& value : range) {
    if (!first) out << ',';
    first = false;
    write(out, value);
  }
  out << ']';
}

void string_array(std::ostream& out, const std::vector<std::string>& values) {
  array_json(out, values, [](std::ostream& stream, const std::string& value) {
    json_text::write_string(stream, value);
  });
}

void write_symbol(std::ostream& out, const std::optional<SymbolFact>& symbol) {
  if (!symbol) {
    out << "null";
    return;
  }
  out << "{\"id\":" << symbol->id << ",\"name\":";
  json_text::write_string(out, symbol->name);
  out << ",\"kind\":\"" << symbol_name(symbol->kind) << "\",\"level\":" << symbol->level
      << ",\"offset\":";
  json_text::write_nullable(out, symbol->offset);
  out << ",\"value\":";
  json_text::write_nullable(out, symbol->value);
  out << ",\"decl\":";
  json_text::write_range(out, symbol->decl);
  const auto& use = symbol->use;
  out << ",\"use\":{\"references\":" << use.references << ",\"reads\":" << use.reads
      << ",\"calls\":" << use.calls << ",\"assigned\":" << std::boolalpha << use.assigned << "}}";
}

void write_reference(std::ostream& out, const std::optional<ReferenceFact>& reference) {
  if (!reference) {
    out << "null";
    return;
  }
  out << "{\"range\":";
  json_text::write_range(out, reference->range);
  out << ",\"use\":";
  json_text::write_string(out, reference->use);
  out << ",\"level_diff\":" << reference->level_diff << ",\"prov\":" << reference->prov << '}';
}

void write_quad(std::ostream& out, const QuadFact& quad) {
  out << "{\"proc\":" << quad.proc << ",\"index\":" << quad.index << ",\"text\":";
  json_text::write_string(out, quad.text);
  out << ",\"prov\":" << quad.prov << ",\"relation\":";
  json_text::write_string(out, quad.relation);
  out << ",\"patches\":";
  array_json(out, quad.patches, [](std::ostream& stream, std::size_t seq) { stream << seq; });
  out << '}';
}

void write_downstream(std::ostream& out, const DownstreamRecord& record) {
  out << "{\"stage\":\"" << stage_name(record.stage) << "\",\"index\":" << record.index
      << ",\"text\":";
  json_text::write_string(out, record.text);
  out << ",\"quad_prov\":" << record.quad_prov << ",\"line\":";
  json_text::write_nullable(out, record.line);
  out << ",\"from_registry\":" << std::boolalpha << record.from_registry << '}';
}

void write_diag(std::ostream& out, const Diag& diag) {
  constexpr std::array levels{"note", "warning", "error", "fatal"};
  out << "{\"code\":" << diag.code << ",\"severity\":\"" << levels[static_cast<std::size_t>(diag.severity)]
      << "\",\"range\":";
  json_text::write_range(out, diag.range);
  out << ",\"message\":";
  json_text::write_string(out, diag.message);
  out << ",\"message_en\":";
  json_text::write_string(out, diag.message_en);
  out << ",\"notes\":";
  string_array(out, diag.notes);
  out << ",\"fixes\":";
  array_json(out, diag.fixes, [](std::ostream& stream, const FixIt& fix) {
    stream << "{\"range\":";
    json_text::write_range(stream, fix.range);
    stream << ",\"replacement\":";
    json_text::write_string(stream, fix.replacement);
    stream << '}';
  });
  out << ",\"catalog\":";
  if (const auto code = explain_code(diag.code)) {
    out << "{\"rule\":";
    json_text::write_string(out, code->rule);
    out << ",\"title\":";
    json_text::write_string(out, code->title);
    out << ",\"example\":";
    json_text::write_string(out, code->example);
    out << ",\"hint\":";
    json_text::write_string(out, code->hint);
    out << '}';
  } else {
    out << "null";
  }
  out << '}';
}

}  // namespace

ExplainIndex::ExplainIndex(ExplainInputs inputs)
    : inputs_(inputs), edges_(inputs.registry ? inputs.registry->size() + 1 : 1) {
  if (!inputs.registry) return;
  for (const auto& record : inputs.registry->records()) {
    for (const auto parent : record.parents) edges_[parent].push_back(record.id);
  }
  if (!inputs.module) return;
  for (const auto& function : inputs.module->functions) {
    for (std::uint32_t i = 0; i < function.code.size(); ++i) {
      const auto& q = function.code[i];
      QuadFact fact{function.proc, i, quad_text(q), q.prov, {}, {}};
      for (const auto& patch : inputs.ledger) {
        if (patch.proc == function.proc && touches(patch, i)) fact.patches.push_back(patch.seq);
      }
      std::ranges::sort(fact.patches);
      const auto duplicates = std::ranges::unique(fact.patches);
      fact.patches.erase(duplicates.begin(), duplicates.end());
      const auto range = inputs.registry->contains(q.prov) ? inputs.registry->source_of(q.prov)
                                                          : std::nullopt;
      quads_.push_back({std::move(fact), range});
    }
  }
  std::ranges::sort(quads_, {}, [](const IndexedQuad& q) {
    return std::pair{q.fact.proc, q.fact.index};
  });
}

std::vector<ProvId> ExplainIndex::roots(std::span<const ProvId> seeds) const {
  // 多源广搜记录最近的根，等距时优先使用先给定的根。
  std::vector<ProvId> owners(edges_.size(), kNoProv);
  std::vector<ProvId> queue;
  const auto add = [&](ProvId id, ProvId root) {
    if (id == kNoProv || id >= owners.size() || owners[id] != kNoProv) return;
    owners[id] = root;
    queue.push_back(id);
  };
  for (auto seed : seeds) add(seed, seed);
  for (std::size_t i = 0; i < queue.size(); ++i) {
    const auto id = queue[i];
    for (const auto child : edges_[id]) add(child, owners[id]);
  }
  return owners;
}

ExplainReport ExplainIndex::explain_at(std::uint32_t file, std::uint32_t line,
                                       std::uint32_t col) const {
  const auto& inputs = inputs_;
  ExplainReport report{};
  report.query = {line, col, 0};
  locate_token(report, inputs.tokens, file);
  const auto* token = report.token ? &inputs.tokens[*report.token] : nullptr;
  for (const auto& diag : inputs.diags) {
    if (diagnostic_at(diag.range, file, {line, col}, token)) report.diags.push_back(diag);
  }
  if (!token) return report;

  report.syntax_path = syntax_path(inputs.events, *report.token);
  collect_symbol(report, inputs, *token);
  std::optional<SourceRange> statement;
  if (inputs.ast && !inputs.ast->empty()) {
    const auto point = contains(token->range, file, {line, col}) ? Coordinate{line, col}
                                                                 : at(token->range.begin);
    statement = collect_ast(report, *inputs.ast, file, point);
  }
  if (inputs.module && inputs.registry) {
    const auto reachable = roots(std::span(&token->prov, 1));
    for (const auto& row : quads_) {
      const auto id = row.fact.prov;
      const bool direct = id != token->prov && id < reachable.size() && reachable[id] != kNoProv;
      if (!direct && !(statement && row.range && in_statement(*row.range, *statement))) continue;
      report.quads.push_back(row.fact);
      report.quads.back().relation = direct ? "direct" : "statement";
    }
    std::vector<ProvId> seeds;
    for (const auto& quad : report.quads) {
      if (quad.prov != kNoProv) seeds.push_back(quad.prov);
    }
    if (!seeds.empty()) collect_downstream(report, inputs, seeds, roots(seeds));
  }
  return report;
}

ExplainReport explain_at(const ExplainInputs& inputs, std::uint32_t file,
                         std::uint32_t line, std::uint32_t col) {
  return ExplainIndex(inputs).explain_at(file, line, col);
}

std::string explain_text(const ExplainReport& report) {
  auto out = json_text::stream();
  out << "位置与单词\n";
  write_position(out, report.query);
  out << " token ";
  if (report.token) out << *report.token;
  else out << '-';
  out << "\n语法路径\n";
  for (const auto& [rule, range] : report.syntax_path) {
    out << nonterm_name(rule) << ' ';
    write_range_text(out, range);
    out << '\n';
  }
  out << "AST 路径\n";
  for (const auto node : report.ast_path) out << node << '\n';
  out << "符号与引用\n";
  if (report.symbol) {
    const auto& symbol = *report.symbol;
    out << 's' << symbol.id << ' ' << symbol.name << ' ' << symbol_name(symbol.kind)
        << " 层 " << symbol.level;
    if (symbol.offset) out << " 偏移 " << *symbol.offset;
    if (symbol.value) out << " 值 " << *symbol.value;
    out << " 声明 ";
    write_range_text(out, symbol.decl);
    out << '\n';
  }
  if (report.reference) {
    out << report.reference->use << " 层差 " << report.reference->level_diff << '\n';
  }
  out << "四元式与回填\n";
  for (const auto& quad : report.quads) {
    out << 's' << quad.proc << " #" << quad.index << ' ' << quad.text << ' ' << quad.relation;
    if (!quad.patches.empty()) {
      out << " 回填";
      for (const auto seq : quad.patches) out << ' ' << seq;
    }
    out << '\n';
  }
  out << "P-code 与运行\n";
  for (const auto& record : report.downstream) {
    out << stage_name(record.stage) << ' ' << record.index << ' ' << record.text;
    if (record.line) out << " 行 " << *record.line;
    out << '\n';
  }
  out << "诊断\n";
  for (const auto& diag : report.diags) {
    out << 'E' << diag.code << ' ' << severity_name(diag.severity) << ' ' << diag.message << '\n';
    if (explain_code(diag.code)) out << explain_code_text(diag.code);
    for (const auto& note : diag.notes) out << note << '\n';
  }
  out << "说明\n";
  for (const auto& note : report.notes) out << note << '\n';
  return out.str();
}

std::string explain_json(const ExplainReport& report, Profile profile) {
  auto out = json_text::stream();
  out << "{\"version\":1,\"profile\":\"" << profile_name(profile) << "\",\"explain\":{\"query\":";
  json_text::write_pos(out, report.query);
  out << ",\"token\":";
  json_text::write_nullable(out, report.token);
  out << ",\"syntax_path\":";
  array_json(out, report.syntax_path, [](std::ostream& stream, const auto& entry) {
    stream << "{\"rule\":";
    json_text::write_string(stream, nonterm_name(entry.first));
    stream << ",\"range\":";
    json_text::write_range(stream, entry.second);
    stream << '}';
  });
  out << ",\"ast_path\":";
  array_json(out, report.ast_path, [](std::ostream& stream, SyntaxId id) { stream << id; });
  out << ",\"symbol\":";
  write_symbol(out, report.symbol);
  out << ",\"reference\":";
  write_reference(out, report.reference);
  out << ",\"quads\":";
  array_json(out, report.quads, write_quad);
  out << ",\"downstream\":";
  array_json(out, report.downstream, write_downstream);
  out << ",\"diags\":";
  array_json(out, report.diags, write_diag);
  out << ",\"notes\":";
  string_array(out, report.notes);
  out << "}}";
  return out.str();
}

}  // namespace pl0::explain
