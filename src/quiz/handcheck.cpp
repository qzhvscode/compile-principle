#include "handcheck.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <regex>
#include <sstream>
#include <stdexcept>

#include "../pipeline/explain.hpp"

namespace pl0::quiz {
namespace {

using O = Operand::Kind;
using Q = QOp;
namespace json = explain::json_text;

std::string_view trim(std::string_view value) {
  const auto first = value.find_first_not_of(" \t\r\n");
  if (first == std::string_view::npos) return {};
  return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

std::string compact(std::string_view value) {
  std::string result;
  for (auto c : value) {
    if (c == ' ' || c == '\r' || c == '\n' || c == '\t' || c == '|') continue;
    result += c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
  }
  return result;
}

std::vector<std::string_view> split(std::string_view text, char delimiter) {
  std::vector<std::string_view> result;
  for (auto i = text.find(delimiter); i != std::string_view::npos; i = text.find(delimiter)) {
    result.push_back(trim(text.substr(0, i)));
    text.remove_prefix(i + 1);
  }
  result.push_back(trim(text));
  return result;
}

std::vector<std::string_view> columns(std::string_view line) {
  if (line.starts_with('|')) line.remove_prefix(1);
  if (line.ends_with('|')) line.remove_suffix(1);
  return split(line, '|');
}

std::optional<std::int64_t> number(std::string_view text) {
  text = trim(text);
  if (text.empty()) return {};
  std::int64_t value = 0;
  const auto end = text.data() + text.size();
  const auto parsed = std::from_chars(text.data(), end, value);
  return parsed.ec == std::errc{} && parsed.ptr == end ? std::optional{value} : std::nullopt;
}

std::string unbold(std::string_view text) {
  std::string value(text);
  for (auto i = value.find("**"); i != std::string::npos; i = value.find("**", i)) value.erase(i, 2);
  return value;
}

std::string_view status_name(CheckStatus status) {
  constexpr std::array names{"ok", "mismatch", "missing", "extra"};
  return names.at(static_cast<std::size_t>(status));
}

std::string_view explanation(CheckStatus status) {
  constexpr std::array lines{"与编译产物一致。", "该项与编译产物不同，核对操作数、位置或顺序。",
                              "提交中缺少该项。", "该提交项没有对应的编译产物。"};
  return lines.at(static_cast<std::size_t>(status));
}

struct Row {
  std::string id;
  std::string text;
  Evidence proof;
};

void append(HandcheckReport& report, CheckStatus status, const Row& row, std::string given = {}) {
  report.items.push_back({row.id, status, status == CheckStatus::Extra ? "" : row.text,
                          std::move(given), std::string(explanation(status)), {row.proof}});
}

HandcheckReport finish(HandcheckReport report) {
  report.total = report.items.size();
  for (const auto& item : report.items) {
    if (item.status == CheckStatus::Ok) ++report.ok_count;
    else if (!report.first_error) report.first_error = item.item;
  }
  report.passed = report.ok_count == report.total;
  return report;
}

Row row(std::string view, std::string id, std::string text) {
  Evidence proof{std::move(view), {id}, {}, {}};
  return {std::move(id), std::move(text), std::move(proof)};
}

void add_range(Row& value, SourceRange range, ProvId prov) {
  value.proof.ranges.push_back(range);
  if (prov != kNoProv) value.proof.prov.push_back(prov);
}

void add_origin(Row& value, const pipeline::CompileResult& result, ProvId prov) {
  if (const auto it = result.sources.find(prov); it != result.sources.end()) {
    add_range(value, it->second, prov);
  }
}

const Module& module_of(const pipeline::CompileResult& result) {
  if (!result.module) throw std::invalid_argument("手算核对需要可用四元式模块");
  return *result.module;
}

std::string sym(SymId id) { return "s" + std::to_string(id); }

bool named(std::span<const Symbol> symbols, std::int64_t id, std::string_view value) {
  return id >= 0 && static_cast<std::size_t>(id) < symbols.size() &&
         (value == symbols[static_cast<std::size_t>(id)].name || value == sym(static_cast<SymId>(id)));
}

constexpr std::array kQuadOps{"add", "sub", "mul", "div", "mod", "neg", "odd", "assign", "jmp",
                              "jeq", "jne", "jlt", "jle", "jgt", "jge", "jz", "label", "param",
                              "call", "ret", "enter", "read", "write", "nop"};
constexpr std::array kDisplayOps{"Add", "Sub", "Mul", "Div", "Mod", "Neg", "Odd", "Assign", "Jmp",
                                 "JEq", "JNe", "JLt", "JLe", "JGt", "JGe", "Jz", "Label", "Param",
                                 "Call", "Ret", "Enter", "Read", "Write", "Nop"};

bool is_separator_cell(std::string_view cell) {
  cell = trim(cell);
  if (cell.empty()) return false;
  bool has_dash = false;
  for (char c : cell) {
    if (c == '-') has_dash = true;
    else if (c != ':') return false;
  }
  return has_dash;
}

std::string operation(std::string_view text, QOp expected_op) {
  const auto name = compact(text);
  if (expected_op == QOp::Neg && name == "-") return "neg";
  static const std::map<std::string_view, std::string_view> aliases{
      {"+","add"}, {"-","sub"}, {"*","mul"}, {"/","div"}, {"%","mod"}, {"uminus","neg"},
      {":=","assign"}, {"j","jmp"}, {"jf","jz"}, {"=","jeq"}, {"==","jeq"}, {"j=","jeq"},
      {"j==","jeq"}, {"<>","jne"}, {"!=","jne"}, {"j<>","jne"}, {"j!=","jne"},
      {"<","jlt"}, {"j<","jlt"}, {"<=","jle"}, {"j<=","jle"},
      {">","jgt"}, {"j>","jgt"}, {">=","jge"}, {"j>=","jge"}};
  if (const auto it = aliases.find(name); it != aliases.end()) return std::string(it->second);
  return name;
}

std::string operand(Operand value) {
  switch (value.kind) {
    case O::None: return "-";
    case O::Sym: return sym(static_cast<SymId>(value.value));
    case O::Temp: return "t" + std::to_string(value.value);
    case O::Label: return "L" + std::to_string(value.value);
    default: return std::to_string(value.value);
  }
}

std::string text(const Quad& quad, std::size_t index) {
  return std::to_string(index) + " | (" + kDisplayOps.at(static_cast<std::size_t>(quad.op)) + ", " +
         operand(quad.a1) + ", " + operand(quad.a2) + ", " + operand(quad.res) + ")";
}

struct QuadInput {
  std::int64_t printed;
  std::string line;
  std::string tuple;
};

using Temps = std::pair<std::map<std::int64_t, std::int64_t>, std::map<std::int64_t, std::int64_t>>;

bool visible_constant(const Module& module, SymId proc, std::int64_t expected, std::string_view value) {
  for (auto owner = proc; owner < module.symbols.size(); owner = module.symbols[owner].scope) {
    for (const auto& symbol : module.symbols) {
      if (symbol.scope != owner || !named(module.symbols, symbol.id, value)) continue;
      return symbol.kind == SymKind::Const && symbol.value == expected;
    }
  }
  return false;
}

bool equal_operand(const Module& module, SymId proc, Operand value, std::string_view input,
                   std::int64_t shift, Temps& temps) {
  input = trim(input);
  switch (value.kind) {
    case O::None: return input == "-";
    case O::Const:
      return number(input) == value.value || visible_constant(module, proc, value.value, input);
    case O::Sym: return named(module.symbols, value.value, input);
    case O::Label: return compact(input) == "l" + std::to_string(value.value);
    case O::QuadIndex:
      if (input.starts_with('@')) input.remove_prefix(1);
      return number(input) == (value.value + shift);
    case O::Temp: {
      if (!input.starts_with('t') && !input.starts_with('T')) return false;
      const auto id = number(input.substr(1));
      if (!id || *id < 0) return false;
      const auto existing = temps.first.find(value.value);
      if (existing != temps.first.end()) return existing->second == *id;
      if (temps.second.contains(*id)) return false;
      temps.first.emplace(value.value, *id);
      temps.second.emplace(*id, value.value);
      return true;
    }
  }
  return false;
}

bool compare_tuple(const Module& module, SymId proc, const Quad& expected, const QuadInput& input,
                   std::int64_t shift, Temps& temps) {
  const auto open = input.tuple.find('(');
  const auto close = input.tuple.rfind(')');
  if (open == std::string::npos || close == std::string::npos || close <= open) return false;
  const auto parts = split(std::string_view(input.tuple).substr(open + 1, close - open - 1), ',');
  if (parts.size() != 4 ||
      operation(parts[0], expected.op) != kQuadOps.at(static_cast<std::size_t>(expected.op))) {
    return false;
  }
  auto checked = temps;
  if (!equal_operand(module, proc, expected.a1, parts[1], shift, checked) ||
      !equal_operand(module, proc, expected.a2, parts[2], shift, checked) ||
      !equal_operand(module, proc, expected.res, parts[3], shift, checked)) return false;
  temps = std::move(checked);
  return true;
}

std::optional<SymId> function_named(const Module& module, std::string_view name) {
  name = trim(name);
  if (name == "主程序" || name.starts_with("主程序（")) return SymId{0};
  if (name.starts_with("proc ")) name = trim(name.substr(5));
  if (name.starts_with('\x60')) {
    name.remove_prefix(1);
    name = name.substr(0, name.find('\x60'));
  } else {
    const auto explanation = name.find("（");
    if (explanation != std::string_view::npos) name = name.substr(0, explanation);
    name = name.substr(0, name.find_first_of(" \t"));
  }
  for (const auto& fn : module.functions) {
    if (named(module.symbols, fn.proc, name) || number(name) == static_cast<std::int64_t>(fn.proc)) {
      return fn.proc;
    }
  }
  return {};
}

HandcheckReport check_quads(std::string_view answer, const pipeline::CompileResult& result,
                            HandcheckOptions options) {
  const auto& module = module_of(result);
  std::map<SymId, std::vector<QuadInput>> input;
  SymId proc = 0;
  std::optional<SymId> course_proc;
  std::optional<std::size_t> after_col;
  bool skip_table = false;
  for (const auto line : split(answer, '\n')) {
    if (line.empty()) {
      skip_table = false;
      continue;
    }
    if (line.starts_with("## ")) {
      skip_table = false;
      after_col.reset();
      if (const auto found = function_named(module, line.substr(3))) proc = *found;
      continue;
    }
    if (line.starts_with("proc ")) {
      skip_table = false;
      after_col.reset();
      proc = function_named(module, line).value_or(kNoSym);
      continue;
    }
    if (line.starts_with('\x60') && line.find("序号从") != std::string_view::npos) {
      skip_table = false;
      course_proc = function_named(module, line);
      if (course_proc) proc = *course_proc;
      continue;
    }
    const auto fields = columns(line);
    if (fields.size() < 2) continue;
    if (is_separator_cell(fields.front())) continue;
    const auto after = std::ranges::find(fields, "回填后");
    if (after != fields.end()) {
      skip_table = false;
      after_col = static_cast<std::size_t>(after - fields.begin());
      continue;
    }
    if (std::ranges::find(fields, "四元式") != fields.end()) {
      skip_table = false;
      continue;
    }
    std::size_t index_col = 0;
    if (!number(fields.front()) && fields.size() > 2 && number(fields[1])) {
      index_col = 1;
      if (!fields[0].empty()) proc = function_named(module, fields[0]).value_or(kNoSym);
    }
    const auto printed = number(fields[index_col]);
    if (!printed) {
      if (line.find('(') == std::string_view::npos) skip_table = true;
      continue;
    }
    if (skip_table || index_col + 1 >= fields.size()) continue;
    const auto tuple = after_col && *after_col < fields.size() &&
                       fields[*after_col].starts_with('(') ? fields[*after_col] : fields[index_col + 1];
    input[proc].push_back({*printed, std::string(line), unbold(tuple)});
  }

  HandcheckReport report{};
  report.profile = result.profile;
  // §7.3 的阶段表明示函数且单列回填后结果，允许只核对该函数并省去合成入口。
  const bool course = course_proc && after_col && input.size() == 1 && input.contains(*course_proc);
  for (const auto& fn : module.functions) {
    if (course && fn.proc != *course_proc) continue;
    const std::size_t start = course ? 1 : 0;
    auto& rows = input[fn.proc];
    const auto first = rows.empty() ? std::int64_t{0} : rows.front().printed;
    const auto inferred_base = [&]() -> std::int64_t {
      if (options.base) return static_cast<std::int64_t>(*options.base);
      if (first == 99) return 99;
      if (first >= 100 && first < 100 + static_cast<std::int64_t>(fn.code.size())) return 100;
      return first > 100 ? first : 0;
    }();
    const auto shift = course && inferred_base == 99 && first == 100 ? 99 :
                       inferred_base - static_cast<std::int64_t>(start);
    std::map<std::size_t, const QuadInput*> indexed;
    std::vector<std::size_t> order;
    std::vector<const QuadInput*> extras;
    for (const auto& given : rows) {
      if (given.printed < shift || given.printed >= shift + static_cast<std::int64_t>(fn.code.size())) {
        extras.push_back(&given);
        continue;
      }
      const auto index = static_cast<std::size_t>(given.printed - shift);
      if (index < start || index >= fn.code.size() || !indexed.emplace(index, &given).second) {
        extras.push_back(&given);
      } else {
        order.push_back(index);
      }
    }
    std::size_t rank = 0;
    Temps temps;
    for (std::size_t i = start; i < fn.code.size(); ++i) {
      const auto& quad = fn.code[i];
      auto expected = row("quad", "quad:" + std::to_string(fn.proc) + "#" + std::to_string(i), text(quad, i));
      add_origin(expected, result, quad.prov);
      const auto given = indexed.find(i);
      if (given == indexed.end()) {
        append(report, CheckStatus::Missing, expected);
        continue;
      }
      const bool ordered = order.at(rank++) == i;
      const bool equal = ordered && compare_tuple(module, fn.proc, quad, *given->second, shift, temps);
      append(report, equal ? CheckStatus::Ok : CheckStatus::Mismatch, expected, given->second->line);
      if (!equal) {
        report.items.back().explanation =
            "核对操作符、操作数、临时量的一一对应及换算后的跳转目标，四元式顺序须一致。";
      }
    }
    for (const auto* extra : extras) {
      const auto id = "quad:" + std::to_string(fn.proc) + "#extra-" + std::to_string(extra->printed);
      append(report, CheckStatus::Extra, row("quad", id, {}), extra->line);
    }
    input.erase(fn.proc);
  }
  for (const auto& [id, rows] : input) {
    for (const auto& entry : rows) append(report, CheckStatus::Extra,
        row("quad", "quad:unknown-" + std::to_string(id) + "#" + std::to_string(entry.printed), {}),
        entry.line);
  }
  return report;
}

std::string list_s(std::span<const std::uint32_t> values) {
  std::string text = "[";
  for (std::size_t i = 0; i < values.size(); ++i) {
    if (i != 0) text += ',';
    text += std::to_string(values[i]);
  }
  return text + "]";
}

std::vector<Row> patch_rows(const pipeline::CompileResult& result, const HandcheckOptions& options) {
  if (options.bottom_up && result.profile != Profile::Advanced) {
    throw std::invalid_argument("自底向上回填核对需要 advanced 档位");
  }
  module_of(result);
  const auto& ledger = options.bottom_up ? result.bottom_up_ledger : result.ledger;
  if (options.bottom_up && !result.bottom_up_equal) {
    throw std::invalid_argument("自底向上回填核对需要可用的双路径结果");
  }
  std::vector<Row> rows;
  for (const auto& step : ledger) {
    std::string operation_text;
    if (step.op == ir::PatchOp::MakeList) operation_text = "makelist " + list_s(step.sites);
    else if (step.op == ir::PatchOp::Backpatch) {
      operation_text = "backpatch " + list_s(step.sites) + " -> " + std::to_string(*step.target);
    } else {
      operation_text = "merge " + list_s(step.inputs.at(0)) + " " + list_s(step.inputs.at(1)) +
                       " = " + list_s(step.sites);
    }
    auto value = row(options.bottom_up ? "backpatch_bottom_up" : "backpatch",
                     "backpatch#" + std::to_string(step.seq),
                     std::to_string(step.proc) + " " + operation_text);
    add_origin(value, result, step.prov);
    rows.push_back(std::move(value));
  }
  return rows;
}

std::string renumber(std::string_view value, std::int64_t shift) {
  if (shift == 0) return compact(value);
  static const std::regex digit(R"([0-9]+)");
  const std::string line(value);
  std::string normalized;
  std::size_t last = 0;
  for (auto it = std::sregex_iterator(line.begin(), line.end(), digit); it != std::sregex_iterator{}; ++it) {
    const auto position = static_cast<std::size_t>(it->position());
    normalized += line.substr(last, position - last);
    const auto raw = number(it->str());
    normalized += raw ? std::to_string(*raw - shift) : it->str();
    last = position + static_cast<std::size_t>(it->length());
  }
  return compact(normalized + line.substr(last));
}

std::pair<std::string_view, std::string_view> prefix(std::string_view line) {
  if (line.starts_with('|')) line = trim(line.substr(1));
  if (line.ends_with('|')) line = trim(line.substr(0, line.size() - 1));
  const auto start = line.find_first_of(" \t|");
  if (start == std::string_view::npos) return {{}, line};
  auto rest = trim(line.substr(start + 1));
  if (rest.starts_with('|')) rest = trim(rest.substr(1));
  return {line.substr(0, start), rest};
}

std::optional<std::int64_t> first_site(std::string_view text) {
  for (std::size_t pos = 0; pos < text.size();) {
    const auto open = text.find('[', pos);
    if (open == std::string_view::npos) break;
    const auto close = text.find_first_of(",]", open + 1);
    if (close == std::string_view::npos) break;
    if (const auto value = number(text.substr(open + 1, close - open - 1))) return value;
    pos = close + 1;
  }
  return {};
}

std::vector<Row> table_rows(std::string_view name, const pipeline::CompileResult& result) {
  std::vector<Row> rows;
  if (name == "symtab") {
    constexpr std::array kinds{"Const", "Var", "Param", "RefParam", "Proc", "Func", "Array"};
    for (const auto& symbol : result.symbols) {
      if (symbol.id < result.hidden.size() && result.hidden[symbol.id]) continue;
      const auto has_offset = symbol.kind == SymKind::Var || symbol.kind == SymKind::Param ||
                              symbol.kind == SymKind::RefParam || symbol.kind == SymKind::Array;
      const auto size = symbol.frame_size > 0 ? std::to_string(symbol.frame_size) : "-";
      auto value = row("symtab", "symtab:" + std::to_string(symbol.id),
                       sym(symbol.id) + " | " + kinds.at(static_cast<std::size_t>(symbol.kind)) + " | " +
                       std::to_string(symbol.level) + " | " + (has_offset ? std::to_string(symbol.offset) : "-") +
                       " | " + size);
      add_range(value, symbol.decl, symbol.prov);
      rows.push_back(std::move(value));
    }
  } else if (name == "xref") {
    for (const auto& xref : result.xref) {
      for (const auto& ref : xref.references) {
        const auto pos = std::to_string(ref.range.begin.line) + ":" + std::to_string(ref.range.begin.col);
        const auto use = ref.use == RefUse::Read ? "read" : ref.use == RefUse::Write ? "write" : "call";
        auto value = row("xref", "xref:" + std::to_string(xref.symbol) + "@" + pos,
                         sym(xref.symbol) + " | " + pos + " | " + use + " | " + std::to_string(ref.level_diff));
        add_range(value, ref.range, ref.prov);
        rows.push_back(std::move(value));
      }
    }
  } else {
    const auto& module = module_of(result);
    for (const auto& fn : module.functions) {
      const auto slot = [&](std::size_t offset, std::string name_text) {
        const auto index = std::to_string(offset);
        return row("symtab", "frame:" + std::to_string(fn.proc) + "#" + index,
                   sym(fn.proc) + " | " + index + " | " + name_text);
      };
      rows.push_back(slot(0, "SL"));
      rows.push_back(slot(1, "DL"));
      rows.push_back(slot(2, "RA"));
      std::vector<const Symbol*> locals;
      for (const auto& symbol : module.symbols) {
        if (symbol.id < result.hidden.size() && result.hidden[symbol.id]) continue;
        if (symbol.scope == fn.proc &&
            (symbol.kind == SymKind::Var || symbol.kind == SymKind::Param ||
             symbol.kind == SymKind::RefParam)) {
          locals.push_back(&symbol);
        }
      }
      std::ranges::stable_sort(locals, {}, &Symbol::offset);
      for (const auto* symbol : locals) {
        auto value = slot(static_cast<std::size_t>(symbol->offset), sym(symbol->id));
        add_range(value, symbol->decl, symbol->prov);
        rows.push_back(std::move(value));
      }
    }
  }
  return rows;
}

bool form_line(std::string_view line) {
  return line.starts_with("proc ") || line.starts_with('@') || line.starts_with('(') ||
         line.starts_with("order:");
}

std::vector<Row> form_rows(const Module& module) {
  std::vector<Row> rows;
  const auto add = [&](std::string_view view, const std::string& value) {
    std::size_t index = 0;
    for (const auto line : split(value, '\n')) {
      if (form_line(line)) rows.push_back(row(std::string(view), std::string(view) + "#" +
                                             std::to_string(index++), std::string(line)));
    }
  };
  add("postfix", ir::postfix_text(ir::to_postfix(module)));
  add("triples", ir::triples_text(ir::to_triples(module)));
  add("indirect_triples", ir::indirect_triples_text(ir::to_indirect(module)));
  return rows;
}

bool patch_line(std::string_view text) {
  const auto operation = [](std::string_view value) {
    return value.starts_with("makelist") || value.starts_with("merge") ||
           value.starts_with("backpatch");
  };
  return operation(text) || operation(prefix(text).second);
}

std::vector<std::string_view> read_rows(std::string_view answer, std::string_view topic) {
  std::vector<std::string_view> values;
  for (const auto line : split(answer, '\n')) {
    if (line.empty() || line.starts_with('#') || line.starts_with("\x60\x60\x60")) continue;
    if ((topic == "forms" && form_line(line)) || (topic == "backpatch" && patch_line(line))) {
      values.push_back(line);
    } else if (topic != "forms" && topic != "backpatch") {
      const auto parts = columns(line);
      if (parts.size() > 1 && !is_separator_cell(parts[0]) && parts[0] != "名称" &&
          parts[0] != "名字" && parts[0] != "符号" && parts[0] != "过程" &&
          parts[0] != "name" && parts[0] != "symbol" && parts[0] != "proc") {
        values.push_back(line);
      }
    }
  }
  return values;
}

bool table_equal(std::string_view want, std::string_view given, std::span<const Symbol> symbols) {
  const auto left = columns(want);
  const auto right = columns(given);
  if (left.size() != right.size()) return false;
  for (std::size_t i = 0; i < left.size(); ++i) {
    if (left[i].starts_with('s')) {
      const auto id = number(left[i].substr(1));
      if (id && named(symbols, *id, right[i])) continue;
    }
    if (compact(left[i]) != compact(right[i])) return false;
  }
  return true;
}

bool form_equal(std::string_view want, std::string_view given, std::span<const Symbol> symbols) {
  // 用词边界校对源码名。指令符号和索引保留各自的位置。
  static const std::regex token(R"([A-Za-z_][A-Za-z_0-9]*|@?[0-9]+|:=|<>|<=|>=|[^\s])");
  const std::string left(want), right(given);
  auto l = std::sregex_iterator(left.begin(), left.end(), token);
  auto r = std::sregex_iterator(right.begin(), right.end(), token);
  const auto end = std::sregex_iterator{};
  bool after_proc = false;
  for (; l != end && r != end; ++l, ++r) {
    const auto item = l->str();
    const bool expect_proc_id = after_proc;
    after_proc = compact(item) == "proc";
    if (expect_proc_id) {
      if (const auto id = number(item); id && named(symbols, *id, r->str())) continue;
    }
    if (item.starts_with('s')) {
      const auto id = number(std::string_view(item).substr(1));
      if (id && named(symbols, *id, r->str())) continue;
    }
    if (compact(item) != compact(r->str())) return false;
  }
  return l == end && r == end;
}

template <typename Equal>
void compare_rows(HandcheckReport& report, const std::vector<Row>& expected,
                  const std::vector<std::string_view>& given, Equal equal) {
  // 对齐增删项，避免一条漏答或多答导致其后的正确行全部误报。
  const auto n = expected.size(), m = given.size();
  if (n * m > 200000) {
    const auto limit = std::min(n, m);
    for (std::size_t i = 0; i < limit; ++i) {
      append(report, equal(expected[i], given[i]) ? CheckStatus::Ok : CheckStatus::Mismatch,
             expected[i], std::string(given[i]));
    }
    for (std::size_t i = limit; i < n; ++i) append(report, CheckStatus::Missing, expected[i]);
    for (std::size_t j = limit; j < m; ++j) {
      const auto view = expected.empty() ? "" : expected.back().proof.view;
      append(report, CheckStatus::Extra, row(view, "extra#" + std::to_string(j), {}), std::string(given[j]));
    }
    return;
  }
  std::vector cost(n + 1, std::vector<std::size_t>(m + 1));
  for (std::size_t i = n + 1; i-- > 0;) {
    for (std::size_t j = m + 1; j-- > 0;) {
      if (i == n || j == m) cost[i][j] = n - i + m - j;
      else cost[i][j] = std::min({cost[i + 1][j] + 1, cost[i][j + 1] + 1,
                                 cost[i + 1][j + 1] + (equal(expected[i], given[j]) ? 0u : 1u)});
    }
  }
  for (std::size_t i = 0, j = 0; i < n || j < m;) {
    const bool same = i < n && j < m && equal(expected[i], given[j]);
    if (i < n && j < m && cost[i][j] == cost[i + 1][j + 1] + (same ? 0u : 1u)) {
      append(report, same ? CheckStatus::Ok : CheckStatus::Mismatch, expected[i++], std::string(given[j++]));
    } else if (i < n && cost[i][j] == cost[i + 1][j] + 1) {
      append(report, CheckStatus::Missing, expected[i++]);
    } else {
      const auto view = i < n ? expected[i].proof.view : expected.empty() ? "" : expected.back().proof.view;
      append(report, CheckStatus::Extra, row(view, "extra#" + std::to_string(j), {}), std::string(given[j]));
      ++j;
    }
  }
}

HandcheckReport check_list(std::string_view name, std::string_view answer,
                           const pipeline::CompileResult& result, HandcheckOptions options) {
  const auto given = read_rows(answer, name);
  HandcheckReport report{};
  report.profile = result.profile;
  if (name == "backpatch") {
    const auto expected = patch_rows(result, options);
    auto shift = static_cast<std::int64_t>(options.base.value_or(0));
    if (!options.base && !given.empty() && !expected.empty()) {
      const auto raw = first_site(given.front()), normal = first_site(expected.front().text);
      if (raw && normal && *raw >= 99 && *normal < 99) shift = *raw - *normal;
    }
    compare_rows(report, expected, given, [&](const Row& want, std::string_view actual) {
      const auto [proc, operation_text] = prefix(want.text);
      const auto [label, input] = prefix(actual);
      const bool has_proc = !label.empty() && label != "makelist" && label != "merge" && label != "backpatch";
      const auto owner = number(proc);
      return (!has_proc || label == proc || (owner && named(result.symbols, *owner, label))) &&
             compact(operation_text) == renumber(has_proc ? input : actual, shift);
    });
  } else if (name == "forms") {
    const auto expected = form_rows(module_of(result));
    compare_rows(report, expected, given, [&](const Row& want, std::string_view actual) {
      return form_equal(want.text, actual, result.symbols);
    });
  } else {
    const auto expected = table_rows(name, result);
    compare_rows(report, expected, given, [&](const Row& want, std::string_view actual) {
      return table_equal(want.text, actual, result.symbols);
    });
  }
  return report;
}

}  // namespace

CheckerRegistry::CheckerRegistry(const HandcheckOptions& options) {
  register_checker({"quad", [options](std::string_view answer, const pipeline::CompileResult& result) {
                      return check_quads(answer, result, options);
                    }});
  for (const std::string_view item : {"backpatch", "symtab", "xref", "frame", "forms"}) {
    register_checker({std::string(item), [item, options](std::string_view answer,
                                                        const pipeline::CompileResult& result) {
                        return check_list(item, answer, result, options);
                      }});
  }
}

void CheckerRegistry::register_checker(Checker checker) {
  if (checker.name.empty() || !checker.check) throw std::invalid_argument("核对器须提供名称和函数");
  const auto name = checker.name;
  if (!checkers_.try_emplace(name, std::move(checker)).second) {
    throw std::invalid_argument("核对器已经注册：" + name);
  }
}

const Checker* CheckerRegistry::find_checker(std::string_view name) const {
  const auto it = checkers_.find(name);
  return it == checkers_.end() ? nullptr : &it->second;
}

std::vector<std::string> CheckerRegistry::list_checkers() const {
  std::vector<std::string> names;
  for (const auto& entry : checkers_) names.push_back(entry.first);
  return names;
}

HandcheckReport CheckerRegistry::check(std::string_view name, std::string_view answer,
                                        const pipeline::CompileResult& result) const {
  const auto* checker = find_checker(name);
  if (!checker) {
    if (name == "first_follow") throw std::invalid_argument("first_follow 等待 A 侧注册核对插件");
    throw std::invalid_argument("未知手算核对项：" + std::string(name));
  }
  return finish(checker->check(answer, result));
}

HandcheckReport handcheck(std::string_view what, std::string_view answer,
                          const pipeline::CompileResult& result, const HandcheckOptions& options) {
  return CheckerRegistry(options).check(what, answer, result);
}

std::string handcheck_json(const HandcheckReport& report) {
  auto out = json::stream();
  out << "{\"version\":1,\"profile\":\"" << profile_name(report.profile)
      << "\",\"handcheck\":{\"total\":" << report.total << ",\"ok_count\":" << report.ok_count
      << ",\"passed\":" << std::boolalpha << report.passed << ",\"first_error\":";
  if (report.first_error) json::write_string(out, *report.first_error);
  else out << "null";
  out << ",\"items\":[";
  for (std::size_t i = 0; i < report.items.size(); ++i) {
    if (i != 0) out << ',';
    const auto& item = report.items[i];
    out << "{\"item\":";
    json::write_string(out, item.item);
    out << ",\"status\":\"" << status_name(item.status) << "\",\"expected\":";
    json::write_string(out, item.expected);
    out << ",\"given\":";
    json::write_string(out, item.given);
    out << ",\"explanation\":";
    json::write_string(out, item.explanation);
    out << ",\"evidence\":[";
    for (std::size_t j = 0; j < item.evidence.size(); ++j) {
      if (j != 0) out << ',';
      const auto& proof = item.evidence[j];
      out << "{\"view\":";
      json::write_string(out, proof.view);
      out << ",\"keys\":[";
      for (std::size_t k = 0; k < proof.keys.size(); ++k) {
        if (k != 0) out << ',';
        json::write_string(out, proof.keys[k]);
      }
      out << "],\"ranges\":[";
      for (std::size_t k = 0; k < proof.ranges.size(); ++k) {
        if (k != 0) out << ',';
        json::write_range(out, proof.ranges[k]);
      }
      out << "],\"prov\":[";
      for (std::size_t k = 0; k < proof.prov.size(); ++k) {
        if (k != 0) out << ',';
        out << proof.prov[k];
      }
      out << "]}";
    }
    out << "]}";
  }
  out << "]}}";
  return out.str();
}

std::string handcheck_text(const HandcheckReport& report) {
  auto out = json::stream();
  out << "手算核对 " << report.ok_count << '/' << report.total << '\n';
  if (report.first_error) out << "首处错误 " << *report.first_error << '\n';
  out << "项目 | 状态 | 期望 | 提交\n";
  for (const auto& item : report.items) {
    out << item.item << " | " << status_name(item.status) << " | " << item.expected << " | "
        << item.given << '\n';
    if (item.status != CheckStatus::Ok) out << "  " << item.explanation << '\n';
  }
  return out.str();
}

}  // namespace pl0::quiz
