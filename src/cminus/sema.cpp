#include "sema.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace pl0::cminus {
namespace {

constexpr int kMaxFrameOffset = 1000000;
constexpr int kMaxEdit = 2;
constexpr int kTooFar = kMaxEdit + 1;

std::string format_location(SourceRange range) {
  return "第 " + std::to_string(range.begin.line) + " 行第 " + std::to_string(range.begin.col) +
         " 列";
}

// 计算受限编辑距离（最大距离 2），用于 E3001 未声明标识符的拼写建议。
int edit_distance(std::string_view left, std::string_view right) {
  if (left.size() > right.size()) std::swap(left, right);
  if (right.size() - left.size() > static_cast<std::size_t>(kMaxEdit)) return kTooFar;

  constexpr std::size_t kCenter = static_cast<std::size_t>(kMaxEdit + 1);
  std::array<int, 2 * kMaxEdit + 3> prev{};
  prev.fill(kTooFar);
  for (std::size_t col = 0; col <= std::min(right.size(), static_cast<std::size_t>(kMaxEdit));
       ++col) {
    prev[kCenter + col] = static_cast<int>(col);
  }
  for (std::size_t row = 1; row <= left.size(); ++row) {
    std::array<int, 2 * kMaxEdit + 3> curr{};
    curr.fill(kTooFar);
    const std::size_t start = row > static_cast<std::size_t>(kMaxEdit)
                                  ? row - static_cast<std::size_t>(kMaxEdit)
                                  : 0;
    const std::size_t end = std::min(right.size(), row + static_cast<std::size_t>(kMaxEdit));
    for (std::size_t col = start; col <= end; ++col) {
      const std::size_t slot = kCenter + col - row;
      curr[slot] =
          col == 0
              ? static_cast<int>(row)
              : std::min({prev[slot + 1] + 1, curr[slot - 1] + 1,
                          prev[slot] + (left[row - 1] != right[col - 1] ? 1 : 0), kTooFar});
    }
    prev = curr;
  }
  return prev[kCenter + right.size() - left.size()];
}

}  // namespace

CMinusSema::CMinusSema(const NameTable& names, DiagSink& diagnostics)
    : names_(names), diagnostics_(diagnostics) {}

std::string_view CMinusSema::spelling(NameId name) const {
  if (name == kNoName) return {};
  const auto text = names_.lookup(name);
  return text ? *text : std::string_view{};
}

void CMinusSema::report(DiagCode code, Severity severity, SourceRange range, std::string message,
                        std::vector<std::string> notes) {
  Diag diag;
  diag.code = code;
  diag.severity = severity;
  diag.range = range;
  diag.message = std::move(message);
  diag.notes = std::move(notes);
  diagnostics_.report(std::move(diag));
}

SymId CMinusSema::append_symbol(Symbol sym) {
  const auto id = static_cast<SymId>(symbols_.size());
  sym.id = id;
  symbols_.push_back(std::move(sym));
  return id;
}

bool CMinusSema::check_and_insert(const std::string& text, Entry entry, SourceRange range) {
  if (scopes_.empty()) throw std::logic_error("符号表作用域栈为空");
  auto& current = scopes_.back();
  if (const auto it = current.bindings.find(text); it != current.bindings.end()) {
    std::vector<std::string> notes;
    if (it->second.has_decl) {
      notes.push_back("前次声明位于" + format_location(it->second.decl));
    } else if (it->second.builtin != BuiltinKind::None) {
      notes.push_back("“" + text + "”为 C− 内置函数");
    }
    report(diag_code::kDuplicateDeclaration, Severity::Error, range,
           "同一作用域内重复声明“" + text + "”", std::move(notes));
    return false;
  }

  // 查找外层最近同名声明，若存在则给出 E3009 遮蔽提示。
  for (std::size_t i = scopes_.size() - 1; i > 0; --i) {
    const auto& outer = scopes_[i - 1];
    if (const auto it = outer.bindings.find(text); it != outer.bindings.end()) {
      std::vector<std::string> notes;
      if (it->second.has_decl) {
        notes.push_back("被遮蔽的外层声明位于" + format_location(it->second.decl));
      } else if (it->second.builtin != BuiltinKind::None) {
        notes.push_back("被遮蔽的是内置函数“" + text + "”");
      }
      report(diag_code::kShadowedDeclaration, Severity::Note, range,
             "局部声明遮蔽外层名字“" + text + "”", std::move(notes));
      break;
    }
  }

  current.bindings.emplace(text, entry);
  current.order.push_back(text);
  return true;
}

std::optional<std::string> CMinusSema::suggest_name(std::string_view target) const {
  if (target.empty()) return std::nullopt;
  const int threshold = target.size() <= 3 ? 1 : kMaxEdit;
  int best_dist = kTooFar;
  std::string best_name;
  int ties = 0;
  std::unordered_set<std::string> visited;

  for (std::size_t i = scopes_.size(); i > 0; --i) {
    for (const auto& candidate : scopes_[i - 1].order) {
      if (!visited.insert(candidate).second) continue;
      const int dist = edit_distance(target, candidate);
      if (dist > threshold) continue;
      if (dist < best_dist) {
        best_dist = dist;
        best_name = candidate;
        ties = 1;
      } else if (dist == best_dist) {
        ++ties;
      }
    }
  }
  if (ties == 1 && best_dist <= threshold) return best_name;
  return std::nullopt;
}

SymId CMinusSema::begin_program(SourceRange range, ProvId prov) {
  if (!symbols_.empty() || !scopes_.empty()) {
    throw std::logic_error("每个 CMinusSema 实例只处理一个程序");
  }
  Symbol root;
  root.name = "$program";
  root.kind = SymKind::Proc;
  root.level = -1;
  root.scope = kNoSym;
  root.decl = range;
  root.prov = prov;
  const auto id = append_symbol(std::move(root));

  LexScope global;
  global.bindings.emplace("input", Entry{kNoSym, BuiltinKind::Input, {}, false});
  global.order.emplace_back("input");
  global.bindings.emplace("output", Entry{kNoSym, BuiltinKind::Output, {}, false});
  global.order.emplace_back("output");
  scopes_.push_back(std::move(global));
  global_offset_ = kFirstLocal;
  last_global_ = {};
  return id;
}

SymId CMinusSema::declare_var(NameId name, TypeKind type, SourceRange range, ProvId prov) {
  const std::string text{spelling(name)};
  const bool global = !current_fn_.has_value();
  if (global) {
    last_global_ = GlobalDecl{true, false, kNoSym, text, type, 0, range};
  }
  if (text.empty()) return kNoSym;

  if (type == TypeKind::Void) {
    report(diag_code::kInvalidArrayOrType, Severity::Error, range,
           "变量“" + text + "”不能声明为 void 类型");
    return kNoSym;
  }

  auto& next_offset = global ? global_offset_ : current_fn_->next_offset;
  if (next_offset >= kMaxFrameOffset) {
    report(diag_code::kInvalidArrayOrType, Severity::Error, range,
           "变量“" + text + "”超出活动记录容量上限");
    return kNoSym;
  }

  Symbol sym;
  sym.name = text;
  sym.kind = SymKind::Var;
  sym.level = global ? 0 : 1;
  sym.scope = global ? 0 : current_fn_->owner;
  sym.offset = next_offset;
  sym.decl = range;
  sym.prov = prov;
  sym.name_id = name;

  const auto id = append_symbol(std::move(sym));
  if (!check_and_insert(text, Entry{id, BuiltinKind::None, range, true}, range)) {
    return kNoSym;
  }
  ++next_offset;
  if (global) last_global_.sym = id;
  return id;
}

SymId CMinusSema::declare_array(NameId name, TypeKind type, std::int64_t length, SourceRange range,
                                ProvId prov) {
  const std::string text{spelling(name)};
  const bool global = !current_fn_.has_value();
  if (global) {
    last_global_ = GlobalDecl{true, false, kNoSym, text, type, 0, range};
  }
  if (text.empty()) return kNoSym;

  bool bad = false;
  if (type == TypeKind::Void) {
    report(diag_code::kInvalidArrayOrType, Severity::Error, range,
           "数组“" + text + "”不能声明为 void 类型");
    bad = true;
  }
  auto& next_offset = global ? global_offset_ : current_fn_->next_offset;
  if (length <= 0) {
    report(diag_code::kInvalidArrayOrType, Severity::Error, range,
           "数组“" + text + "”的长度必须大于 0");
    bad = true;
  } else if (length > static_cast<std::int64_t>(kMaxFrameOffset - next_offset)) {
    report(diag_code::kInvalidArrayOrType, Severity::Error, range,
           "数组“" + text + "”的长度超出活动记录容量上限");
    bad = true;
  }
  if (bad) return kNoSym;

  Symbol sym;
  sym.name = text;
  sym.kind = SymKind::Array;
  sym.level = global ? 0 : 1;
  sym.scope = global ? 0 : current_fn_->owner;
  sym.offset = next_offset;
  sym.decl = range;
  sym.prov = prov;
  sym.name_id = name;
  sym.array.dimensions = {ArrayDimension{0, static_cast<std::int32_t>(length - 1)}};
  sym.array.element_size = 1;

  const auto id = append_symbol(std::move(sym));
  if (!check_and_insert(text, Entry{id, BuiltinKind::None, range, true}, range)) {
    return kNoSym;
  }
  next_offset += static_cast<std::int32_t>(length);
  if (global) last_global_.sym = id;
  return id;
}

SymId CMinusSema::begin_function(NameId name, TypeKind return_type, SourceRange range,
                                 ProvId prov) {
  const std::string text{spelling(name)};
  Symbol sym;
  sym.name = text;
  sym.kind = return_type == TypeKind::Int ? SymKind::Func : SymKind::Proc;
  sym.level = 0;
  sym.scope = 0;
  sym.decl = range;
  sym.prov = prov;
  sym.name_id = name;

  const auto id = append_symbol(std::move(sym));
  bool inserted = false;
  if (!text.empty()) {
    inserted = check_and_insert(text, Entry{id, BuiltinKind::None, range, true}, range);
  }
  last_global_ = GlobalDecl{true, true, inserted ? id : kNoSym, text, return_type, 0, range};

  // 压入形参词法作用域；函数最外层复合语句将复用该作用域，使顶层局部变量与形参重名报 E3002。
  scopes_.push_back(LexScope{});
  current_fn_ = ActiveFunction{id, return_type, kFirstLocal, true};
  return inserted ? id : kNoSym;
}

SymId CMinusSema::declare_param(NameId name, TypeKind type, bool is_array, SourceRange range,
                                ProvId prov) {
  if (!current_fn_) throw std::logic_error("在函数外声明形参");
  const std::string text{spelling(name)};
  ++last_global_.param_count;
  if (text.empty()) return kNoSym;

  if (type == TypeKind::Void) {
    report(diag_code::kInvalidArrayOrType, Severity::Error, range,
           "形参“" + text + "”不能声明为 void 类型");
    return kNoSym;
  }

  Symbol sym;
  sym.name = text;
  sym.kind = is_array ? SymKind::RefParam : SymKind::Param;
  sym.level = 1;
  sym.scope = current_fn_->owner;
  sym.offset = current_fn_->next_offset;
  sym.decl = range;
  sym.prov = prov;
  sym.name_id = name;

  const auto id = append_symbol(std::move(sym));
  if (!check_and_insert(text, Entry{id, BuiltinKind::None, range, true}, range)) {
    return kNoSym;
  }
  ++current_fn_->next_offset;
  symbols_[current_fn_->owner].params.push_back(id);
  return id;
}

bool CMinusSema::enter_block() {
  if (current_fn_ && current_fn_->pending_top_block) {
    current_fn_->pending_top_block = false;
    return false;
  }
  scopes_.push_back(LexScope{});
  return true;
}

void CMinusSema::leave_block(bool pushed_scope) {
  if (pushed_scope && scopes_.size() > 1) {
    scopes_.pop_back();
  }
}

void CMinusSema::end_function() {
  if (!current_fn_) return;
  symbols_[current_fn_->owner].frame_size = current_fn_->next_offset;
  if (scopes_.size() > 1) scopes_.pop_back();
  current_fn_.reset();
}

SymId CMinusSema::finish_program(SourceRange anchor) {
  if (!symbols_.empty()) symbols_[0].frame_size = global_offset_;
  if (!last_global_.present || !last_global_.is_function || last_global_.name != "main" ||
      last_global_.return_type != TypeKind::Void || last_global_.param_count != 0) {
    const auto range = last_global_.present ? last_global_.range : anchor;
    report(diag_code::kInvalidMainEntry, Severity::Error, range,
           "C− 程序的最后一个全局声明必须是 void main(void)");
    return kNoSym;
  }
  return last_global_.sym;
}

LookupResult CMinusSema::lookup(NameId name, SourceRange range) {
  const std::string text{spelling(name)};
  if (text.empty()) return {};
  for (std::size_t i = scopes_.size(); i > 0; --i) {
    const auto& scope = scopes_[i - 1];
    if (const auto it = scope.bindings.find(text); it != scope.bindings.end()) {
      return LookupResult{it->second.sym, it->second.builtin};
    }
  }
  std::vector<std::string> notes;
  if (const auto candidate = suggest_name(text)) {
    notes.push_back("你是不是想写“" + *candidate + "”？");
  }
  report(diag_code::kUndeclaredName, Severity::Error, range, "未声明的标识符“" + text + "”",
         std::move(notes));
  return {};
}

}  // namespace pl0::cminus
