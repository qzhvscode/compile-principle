#include "quad_builder.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace pl0::ir {
namespace {

using Kind = Operand::Kind;

bool is_jump(QOp op) noexcept {
  switch (op) {
    case QOp::Jmp:
    case QOp::JEq:
    case QOp::JNe:
    case QOp::JLt:
    case QOp::JLe:
    case QOp::JGt:
    case QOp::JGe:
    case QOp::Jz: return true;
    default: return false;
  }
}

}  // namespace

PatchList::PatchList(std::shared_ptr<const FunctionTag> owner, std::vector<std::uint32_t> sites)
    : owner_(std::move(owner)), sites_(std::move(sites)) {}

// 方案 §7.1。输入过程编号和过程体层数，建立一份空的活跃函数。
// 声明内层过程时外层尚未发射 Enter，代码与临时量从新函数的下标 0 开始。
void QuadBuilder::begin_function(SymId proc, std::int32_t level) {
  if (proc == kNoSym || level < 0 || (proc == 0 && level != 0)) {
    throw std::logic_error("函数编号或过程体层数无效");
  }
  if (finished_.contains(proc) ||
      std::ranges::any_of(stack_, [proc](const Active& f) { return f.function.proc == proc; })) {
    throw std::logic_error("重复构建同一个过程");
  }
  std::optional<SymId> parent;
  if (!stack_.empty()) {
    const auto& outer = current().function;
    if (!outer.code.empty()) throw std::logic_error("外层函数开始发射后不能再构建内层过程");
    if (level == 0 || level - 1 != outer.level) {
      throw std::logic_error("内层过程体层数必须为当前层加一");
    }
    parent = outer.proc;
  }
  stack_.push_back(
      Active{Function{proc, level, {}}, 0, std::make_shared<PatchList::FunctionTag>(), parent});
}

// 方案 §7.2。输入当前函数，检查入口、结束和所有跳转后归档。
// 失败时保持活跃函数及其账本，便于补发目标或回填后重试。
void QuadBuilder::end_function() {
  auto& active = current();
  auto& f = active.function;
  for (const auto& q : f.code) {
    if (!is_jump(q.op)) continue;
    if (q.res.kind == Kind::None) throw std::logic_error("函数存在未回填跳转");
    if (q.res.kind != Kind::QuadIndex) throw std::logic_error("跳转目标必须是四元式下标");
    if (q.res.value < 0 || static_cast<std::uint64_t>(q.res.value) >= f.code.size()) {
      throw std::logic_error("跳转目标超出函数代码范围");
    }
  }
  if (f.code.empty() || f.code.front().op != QOp::Enter || f.code.front().a1.kind != Kind::Sym ||
      f.code.front().a1.value != f.proc || f.code.back().op != QOp::Ret) {
    throw std::logic_error("函数必须以本过程的 Enter 开始并以 Ret 结束");
  }
  auto& archived = finished_.try_emplace(f.proc).first->second;
  archived = Archived{std::move(f), active.parent};
  stack_.pop_back();
}

std::uint32_t QuadBuilder::nextquad() const {
  return static_cast<std::uint32_t>(current().function.code.size());
}

// 方案 §7.1。输入当前函数的计数器，返回下一个本地临时量。
Operand QuadBuilder::newtemp() {
  auto& next = current().next_temp;
  if (next == std::numeric_limits<std::int64_t>::max()) {
    throw std::logic_error("函数临时量编号耗尽");
  }
  return Operand::temp(next++);
}

// 方案 §7.1。输入操作符、三个操作数和溯源编号，追加并返回本函数下标。
std::uint32_t QuadBuilder::emit(QOp op, Operand a1, Operand a2, Operand res, ProvId prov) {
  const auto index = nextquad();
  if (index == std::numeric_limits<std::uint32_t>::max()) {
    throw std::logic_error("函数四元式下标耗尽");
  }
  current().function.code.push_back(Quad{op, a1, a2, res, prov});
  return index;
}

// 方案 §7.2，课件第 7 章拉链回填。输入待填跳转下标，输出一条单元素链及账本项。
PatchList QuadBuilder::makelist(std::uint32_t site, ProvId prov) {
  require_pending(site);
  PatchList list(current().owner, {site});
  ledger_.push_back(PatchEntry{ledger_.size(),
                               PatchOp::MakeList,
                               current().function.proc,
                               prov,
                               {},
                               list.sites_,
                               std::nullopt,
                               {}});
  return list;
}

// 方案 §7.2，课件第 7 章拉链回填。输入两条待填链，输出保留首次出现顺序的并链。
PatchList QuadBuilder::merge(const PatchList& a, const PatchList& b, ProvId prov) {
  require_pending(a);
  require_pending(b);
  std::vector<std::uint32_t> sites;
  std::unordered_set<std::uint32_t> seen;
  for (const auto* list : {&a, &b}) {
    for (auto site : list->sites_) {
      if (seen.insert(site).second) sites.push_back(site);
    }
  }
  PatchList result(current().owner, std::move(sites));
  ledger_.push_back(PatchEntry{ledger_.size(),
                               PatchOp::Merge,
                               current().function.proc,
                               prov,
                               {a.sites_, b.sites_},
                               result.sites_,
                               std::nullopt,
                               {}});
  return result;
}

// 方案 §7.2，课件第 7 章拉链回填。输入待填链与目标下标，改写并登记每处 res。
// 先核对整条链，再准备账本，避免检查失败时回填一半。
void QuadBuilder::backpatch(const PatchList& list, std::uint32_t target, ProvId prov) {
  require_pending(list);
  if (target > nextquad()) throw std::logic_error("回填目标超过当前下一条四元式");

  auto& f = current().function;
  const auto after = Operand::quad_index(target);
  PatchEntry event{ledger_.size(), PatchOp::Backpatch, f.proc, prov,
                   {list.sites_},  list.sites_,        target, {}};
  event.changes.reserve(list.sites_.size());
  for (auto site : list.sites_) event.changes.push_back({site, f.code[site].res, after});
  ledger_.push_back(std::move(event));
  for (auto site : list.sites_) f.code[site].res = after;
}

// 契约 §5–§6。输入符号归档，输出共享 Module。
// 检查函数和符号编号、作用域及层差的结构约定，按过程编号拷贝已归档函数。
Module QuadBuilder::finish_module(std::vector<Symbol> symbols) const {
  if (!stack_.empty()) throw std::logic_error("仍有函数尚未结束");
  if (finished_.empty() || finished_.begin()->first != 0 ||
      finished_.begin()->second.function.level != 0) {
    throw std::logic_error("模块缺少第 0 层主程序函数");
  }
  for (std::size_t i = 0; i < symbols.size(); ++i) {
    if (symbols[i].id != i) throw std::logic_error("符号编号必须与归档下标一致");
    if ((symbols[i].kind == SymKind::Proc || symbols[i].kind == SymKind::Func) &&
        !finished_.contains(static_cast<SymId>(i))) {
      throw std::logic_error("已声明的过程缺少对应的已建函数");
    }
  }

  Module result{std::move(symbols), {}};
  result.functions.reserve(finished_.size());
  for (const auto& [proc, entry] : finished_) {
    const auto& f = entry.function;
    if (proc != 0) {
      if (proc >= result.symbols.size()) throw std::logic_error("过程没有对应的声明符号");
      const auto& decl = result.symbols[proc];
      if (decl.kind != SymKind::Proc && decl.kind != SymKind::Func) {
        throw std::logic_error("函数编号未指向过程或函数声明");
      }
      const auto parent = finished_.find(decl.scope);
      if (f.level < 1 || decl.level != f.level - 1 || parent == finished_.end() ||
          parent->second.function.level != decl.level ||
          (entry.parent && *entry.parent != decl.scope)) {
        throw std::logic_error("过程声明的父作用域或层数与函数不符");
      }
    }
    for (const auto& q : f.code) {
      if (q.op != QOp::Call) continue;
      if (q.a1.kind != Kind::Sym || q.a1.value < 0 ||
          static_cast<std::uint64_t>(q.a1.value) >= result.symbols.size() ||
          !finished_.contains(static_cast<SymId>(q.a1.value))) {
        throw std::logic_error("Call 指令的目标未指向已建函数");
      }
    }
    result.functions.push_back(f);
  }
  return result;
}

const QuadBuilder::Active& QuadBuilder::current() const {
  if (stack_.empty()) throw std::logic_error("没有活跃函数");
  return stack_.back();
}

QuadBuilder::Active& QuadBuilder::current() {
  if (stack_.empty()) throw std::logic_error("没有活跃函数");
  return stack_.back();
}

void QuadBuilder::require_pending(std::uint32_t site) const {
  const auto& code = current().function.code;
  if (site >= code.size()) throw std::logic_error("待回填位置超出当前函数");
  if (!is_jump(code[site].op)) throw std::logic_error("待回填位置不是跳转指令");
  if (code[site].res.kind != Kind::None) throw std::logic_error("跳转已经有目标，不能重复回填");
}

void QuadBuilder::require_pending(const PatchList& list) const {
  const auto& f = current();
  if (list.owner_ && list.owner_ != f.owner) throw std::logic_error("回填链属于其他函数");
  for (auto site : list.sites_) require_pending(site);
}

}  // namespace pl0::ir
