#include "symbol_table.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <tuple>
#include <unordered_set>
#include <utility>

#include "../lex/name_table.hpp"

namespace pl0 {
namespace {

bool procedure(SymKind kind) {
  return kind == SymKind::Proc || kind == SymKind::Func;
}

bool frame_slot(SymKind kind) {
  return kind == SymKind::Var || kind == SymKind::Param || kind == SymKind::RefParam;
}

std::string location(SourceRange range) {
  return "第 " + std::to_string(range.begin.line) + " 行第 " + std::to_string(range.begin.col) +
         " 列";
}

constexpr int kMaxEdit = 2;
constexpr int kTooFar = kMaxEdit + 1;

// 方案 §4.3、§6.2 S01。输入两个名字，输出编辑距离，超过 2 时返回 3。
// 只计算距主对角线至多两格的位置。每行两端留哨兵，避免整张矩阵及无效的远距离比较。
int edit_distance(std::string_view left, std::string_view right) {
  if (left.size() > right.size()) std::swap(left, right);
  if (right.size() - left.size() > kMaxEdit) return kTooFar;

  constexpr std::size_t kCenter = kMaxEdit + 1;
  std::array<int, 2 * kMaxEdit + 3> previous;
  previous.fill(kTooFar);
  for (std::size_t col = 0; col <= std::min(right.size(), std::size_t{kMaxEdit}); ++col) {
    previous[kCenter + col] = static_cast<int>(col);
  }
  for (std::size_t row = 1; row <= left.size(); ++row) {
    auto current = previous;
    current.fill(kTooFar);
    const auto start = row > kMaxEdit ? row - kMaxEdit : 0;
    const auto end = std::min(right.size(), row + kMaxEdit);
    for (std::size_t col = start; col <= end; ++col) {
      const auto slot = kCenter + col - row;
      current[slot] = col == 0
                          ? static_cast<int>(row)
                          : std::min({previous[slot + 1] + 1, current[slot - 1] + 1,
                                      previous[slot] + (left[row - 1] != right[col - 1]), kTooFar});
    }
    previous = current;
  }
  return previous[kCenter + right.size() - left.size()];
}

}  // namespace

SymbolTable::SymbolTable(const NameTable& names, DiagSink& diagnostics)
    : names_(names), diagnostics_(diagnostics) {}

// 方案 §6.1，课件第 7 章 S34–S35。输入程序头名字和位置，返回 s0。
// 合成过程的声明层是 -1，其作用域栈首项表示第 0 层。
SymId SymbolTable::begin_program(NameId name, SourceRange range, ProvId prov) {
  if (!archive_.empty() || !scopes_.empty()) throw std::logic_error("每张符号表只处理一个程序");
  Symbol program;
  program.kind = SymKind::Proc;
  program.level = -1;
  program.name_id = name;
  program.name = spelling(name);
  program.decl = range;
  program.prov = prov;
  const auto id = append(std::move(program));
  scopes_.push_back(Scope{id, kFirstLocal, {}, {}});
  return id;
}

SymId SymbolTable::declare_const(NameId name, std::int64_t value, SourceRange range, ProvId prov) {
  const auto id = declare(name, SymKind::Const, range, prov);
  if (id != kNoSym) archive_[id].symbol.value = value;
  return id;
}

SymId SymbolTable::declare_var(NameId name, SourceRange range, ProvId prov) {
  return declare(name, SymKind::Var, range, prov);
}

// 方案 §6.1，课件第 8 章 S17。输入过程头，输出过程符号。
// 先向父表插入以支持自调用，再压入过程体作用域。
// 重复过程头（或缺失名字的坏过程头）创建隐藏恢复符号作为过程体所有者，使其过程体照常检查。
SymId SymbolTable::begin_proc(NameId name, SourceRange range, ProvId prov) {
  const auto id = declare(name, SymKind::Proc, range, prov);
  auto owner = id;
  if (owner == kNoSym && !scopes_.empty() && scopes_.back().owner != kNoSym) {
    Symbol recovery;
    recovery.kind = SymKind::Proc;
    recovery.name = std::string{spelling(name)};
    recovery.name_id = name;
    recovery.level = symbol(scopes_.back().owner).level + 1;
    recovery.scope = scopes_.back().owner;
    recovery.decl = range;
    recovery.prov = prov;
    owner = append(std::move(recovery), /*hidden=*/true);
  }
  scopes_.push_back(Scope{owner, kFirstLocal, {}, {}});
  return id;
}

SymId SymbolTable::declare_param(NameId name, SourceRange range, ProvId prov) {
  const auto id = declare(name, SymKind::Param, range, prov);
  if (id != kNoSym) archive_[scopes_.back().owner].symbol.params.push_back(id);
  return id;
}

// 方案 §6.1，课件第 7 章 S34–S35。输入当前块的槽位游标，输出已占帧大小。
// 形参与局部变量占用的范围是 [kFirstLocal, next_offset)，临时量留待后端追加。
std::int32_t SymbolTable::block_ready() {
  if (scopes_.empty()) throw std::logic_error("没有活动作用域");
  const auto& scope = scopes_.back();
  if (scope.owner == kNoSym) return 0;
  archive_[scope.owner].symbol.frame_size = scope.next_offset;
  return scope.next_offset;
}

void SymbolTable::end_proc() {
  if (scopes_.size() <= 1) throw std::logic_error("没有活动过程");
  end_scope();
}

void SymbolTable::end_program() {
  if (scopes_.size() != 1) throw std::logic_error("主程序结束前须退出所有过程");
  end_scope();
}

Resolution SymbolTable::resolve(NameId name, RefUse use, SourceRange range, ProvId prov) {
  return bind(name, use, range, prov, std::nullopt);
}

Resolution SymbolTable::resolve_call(NameId name, std::size_t argc, SourceRange range,
                                     ProvId prov) {
  return bind(name, RefUse::Call, range, prov, argc);
}

const Symbol& SymbolTable::symbol(SymId id) const {
  return archive_.at(id).symbol;
}

bool SymbolTable::hidden(SymId id) const {
  return archive_.at(id).hidden;
}

std::vector<Symbol> SymbolTable::symbols() const {
  std::vector<Symbol> result;
  result.reserve(archive_.size());
  for (const auto& record : archive_) result.push_back(record.symbol);
  return result;
}

// 方案 §6.3。输入声明和引用归档，输出可导出的 xref 快照。
// 按 SymId 取用户声明（跳过隐藏恢复符号），组内按文件号、起始字节排序；同位置保留登记次序。
std::vector<XrefEntry> SymbolTable::xref() const {
  std::vector<XrefEntry> result;
  for (std::size_t i = 1; i < archive_.size(); ++i) {
    if (archive_[i].hidden) continue;
    const auto& decl = archive_[i].symbol;
    const auto& references = archive_[i].references;
    XrefEntry entry{decl.id,      decl.name_id, decl.name, decl.kind, decl.level,
                    std::nullopt, decl.decl,    decl.prov, references};
    if (frame_slot(decl.kind)) entry.offset = decl.offset;
    std::stable_sort(entry.references.begin(), entry.references.end(),
                     [](const Reference& a, const Reference& b) {
                       return std::tie(a.range.file, a.range.begin.offset) <
                              std::tie(b.range.file, b.range.begin.offset);
                     });
    result.push_back(std::move(entry));
  }
  return result;
}

// 方案 §6.1–§6.2，课件第 7 章 S34–S35。输入声明信息，返回归档编号或 kNoSym。
// 本层先判重，外层只提示遮蔽；进入归档后才分配变量和形参的槽位。
SymId SymbolTable::declare(NameId name, SymKind kind, SourceRange range, ProvId prov) {
  if (scopes_.empty()) throw std::logic_error("声明需要活动作用域");
  auto& scope = scopes_.back();
  if (scope.owner == kNoSym || name == kNoName) return kNoSym;
  const auto text = std::string{spelling(name)};
  if (const auto it = scope.names.find(name); it != scope.names.end()) {
    report(diag_code::kDuplicateDeclaration, Severity::Error, range, "重复声明“" + text + "”",
           "前次声明在" + location(symbol(it->second).decl));
    return kNoSym;
  }
  if (const auto outer = find(name, scopes_.size() - 1); outer != kNoSym) {
    report(diag_code::kShadowedDeclaration, Severity::Note, range, "声明遮蔽外层名字“" + text + "”",
           "前次声明在" + location(symbol(outer).decl));
  }

  Symbol decl;
  decl.kind = kind;
  decl.name = text;
  decl.name_id = name;
  decl.level = symbol(scope.owner).level + 1;
  decl.offset = frame_slot(kind) ? scope.next_offset : 0;
  decl.scope = scope.owner;
  decl.decl = range;
  decl.prov = prov;
  const auto id = append(std::move(decl));
  scope.names.emplace(name, id);
  scope.declarations.push_back(id);
  if (frame_slot(kind)) ++scope.next_offset;
  return id;
}

SymId SymbolTable::append(Symbol decl, bool hidden) {
  if (archive_.size() >= kNoSym) throw std::length_error("符号表已超出编号容量");
  const auto id = static_cast<SymId>(archive_.size());
  decl.id = id;
  archive_.push_back(Record{std::move(decl), {}, hidden, false});
  return id;
}

// 方案 §6.1。输入名字和搜索深度，输出最近的声明编号或 kNoSym。
SymId SymbolTable::find(NameId name, std::size_t depth) const {
  while (depth != 0) {
    const auto& entries = scopes_[--depth].names;
    if (const auto it = entries.find(name); it != entries.end()) return it->second;
  }
  return kNoSym;
}

// 扫描当前活跃作用域链，判断当前位置是否处于 proc 自身过程体内（含其嵌套的内层子过程）。
bool SymbolTable::inside_procedure(SymId proc) const noexcept {
  return std::ranges::any_of(scopes_, [proc](const Scope& scope) { return scope.owner == proc; });
}

std::string_view SymbolTable::spelling(NameId name) const {
  if (name == kNoName) return {};
  return names_.lookup(name).value();
}

// 方案 §6.2 S01。输入未声明的名字，返回唯一最佳候选或空视图。
// 名字长度 <= 3 时最大编辑距离为 1，长度 > 3 时为 2；存在多个并列最近候选时不给建议。
std::string_view SymbolTable::suggest(std::string_view name) const {
  const int max_distance = name.size() <= 3 ? 1 : kMaxEdit;
  int best_distance = max_distance + 1;
  std::string_view best_name;
  bool ambiguous = false;
  std::unordered_set<NameId> seen;
  for (std::size_t depth = scopes_.size(); depth > 0; --depth) {
    for (const auto& entry : scopes_[depth - 1].names) {
      if (!seen.insert(entry.first).second) continue;
      const auto& candidate = symbol(entry.second).name;
      const int distance = edit_distance(name, candidate);
      if (distance > max_distance) continue;
      if (distance < best_distance) {
        best_distance = distance;
        best_name = candidate;
        ambiguous = false;
      } else if (distance == best_distance) {
        ambiguous = true;
      }
    }
  }
  return ambiguous ? std::string_view{} : best_name;
}

// 方案 §6.2–§6.3。输入一个有用途的名字和可选实参数量，输出符号和层差。
// 名字已绑定但用途或实参数量不符时，仅计入 references 以抑制多余 S08 告警，不进 xref。
// 过程自递归调用记入 xref 与 references，不计入外部 calls 统计。
Resolution SymbolTable::bind(NameId name, RefUse use, SourceRange range, ProvId prov,
                             std::optional<std::size_t> argc) {
  if (scopes_.empty()) throw std::logic_error("引用需要活动作用域");
  const auto owner = scopes_.back().owner;
  if (owner == kNoSym || name == kNoName) return {};
  const auto id = find(name, scopes_.size());
  if (id == kNoSym) {
    const auto text = spelling(name);
    const auto candidate = suggest(text);
    const auto note =
        candidate.empty() ? std::string{} : "是否要使用“" + std::string{candidate} + "”？";
    report(diag_code::kUndeclaredName, Severity::Error, range,
           "未声明名字“" + std::string{text} + "”", note);
    return {};
  }

  auto& record = archive_[id];
  auto& decl = record.symbol;
  const char* message = nullptr;
  DiagCode code = 0;
  if (use == RefUse::Write && !frame_slot(decl.kind)) {
    code = diag_code::kNotWritable;
    message = "赋值或输入目标不可写";
  } else if (use == RefUse::Call && !procedure(decl.kind)) {
    code = diag_code::kNotCallable;
    message = "调用目标不是过程";
  } else if (use == RefUse::Read && procedure(decl.kind)) {
    code = diag_code::kNotAValue;
    message = "过程不能作为表达式的值";
  }
  if (message != nullptr) {
    failed_bindings_.push_back({id, range, use, code});
    ++decl.use.references;
    report(code, Severity::Error, range, std::string{message} + "：“" + decl.name + "”",
           "声明在" + location(decl.decl));
    return {};
  }
  if (argc && *argc != decl.params.size()) {
    failed_bindings_.push_back({id, range, use, diag_code::kArgumentMismatch});
    ++decl.use.references;
    if (!inside_procedure(id)) record.external_call_attempted = true;
    report(diag_code::kArgumentMismatch, Severity::Error, range,
           "“" + decl.name + "”需要 " + std::to_string(decl.params.size()) + " 个实参，收到 " +
               std::to_string(*argc) + " 个",
           "声明在" + location(decl.decl));
    return {};
  }

  const auto level_diff = symbol(owner).level + 1 - decl.level;
  record.references.push_back(Reference{range, use, level_diff, prov});
  ++decl.use.references;
  switch (use) {
    case RefUse::Read: ++decl.use.reads; break;
    case RefUse::Write: decl.use.assigned = true; break;
    case RefUse::Call:
      if (!inside_procedure(id)) {
        ++decl.use.calls;
        record.external_call_attempted = true;
      }
      break;
  }
  return {id, level_diff};
}

// 方案 §6.1–§6.2 S08。输入退出的作用域，输出其声明的使用警告并弹出查找表。
// 过程的使用在声明它的父层退出时检查，确保已计入后续兄弟过程和父层的调用。
void SymbolTable::end_scope() {
  for (const auto id : scopes_.back().declarations) {
    const auto& decl = symbol(id);
    const char* reason = nullptr;
    if (procedure(decl.kind)) {
      if (decl.use.calls == 0 && !archive_[id].external_call_attempted) reason = "从未被调用";
    } else if (decl.use.references == 0) {
      reason = "未使用";
    } else if (frame_slot(decl.kind) && decl.use.assigned && decl.use.reads == 0) {
      reason = "只写不读";
    }
    if (reason != nullptr) {
      report(diag_code::kUnusedDeclaration, Severity::Warning, decl.decl,
             "“" + decl.name + "”" + reason);
    }
  }
  scopes_.pop_back();
}

void SymbolTable::report(DiagCode code, Severity severity, SourceRange range, std::string message,
                         std::string note) {
  Diag diag;
  diag.code = code;
  diag.severity = severity;
  diag.range = range;
  diag.message = std::move(message);
  if (!note.empty()) diag.notes.push_back(std::move(note));
  diagnostics_.report(std::move(diag));
}

}  // namespace pl0
