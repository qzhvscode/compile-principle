// 全局清理：常量条件跳转化简（branch）、删除不可达代码和无用赋值（dce）、压缩四元式。负责人 C。
#include <set>

#include "cfg.hpp"
#include "liveness.hpp"
#include "passes.hpp"

namespace pl0::opt {

namespace {

Quad nop_of(const Quad& q) { return Quad{QOp::Nop, {}, {}, {}, q.prov}; }

class Notes {
 public:
  Notes(std::string_view pass, const Function& f, std::vector<Remark>& out)
      : pass_(pass), f_(f), out_(out) {}
  void operator()(RemarkKind kind, std::size_t i, std::string message) {
    out_.push_back(Remark{kind, pass_, f_.proc, static_cast<std::uint32_t>(i), f_.code[i].prov,
                          std::move(message)});
  }

 private:
  std::string_view pass_;
  const Function& f_;
  std::vector<Remark>& out_;
};

std::string condition_text(const Module& m, const Quad& q) {
  if (q.op == QOp::Jz) return operand_name(m, q.a1) + " = 0";
  return operand_name(m, q.a1) + " " + std::string(qop_name(q.op).substr(1)) + " " +
         operand_name(m, q.a2);
}

// 课件 10.2.1 第（3）步：不在任何基本块中的语句不可到达；再加上流图里从首结点走不到的块。
// 函数最后的 Ret 保留（后端要求每个函数以 Ret 结尾）。只把它们改成 Nop，最后统一压缩。
bool remove_unreachable(Function& f, Notes& note) {
  const FlowGraph g = build_flow_graph(f);
  const auto reachable = reachable_blocks(g);
  const std::size_t n = f.code.size();
  std::vector<bool> dead(n, false);
  for (std::size_t i = 0; i < n; ++i) {
    const std::size_t b = g.block_of[i];
    const bool unreachable = b == kNoBlock || !reachable[b];
    const bool final_ret = i + 1 == n && f.code[i].op == QOp::Ret;
    dead[i] = unreachable && !final_ret && f.code[i].op != QOp::Nop;
  }
  bool any = false;
  for (std::size_t i = 0; i < n;) {
    if (!dead[i]) {
      ++i;
      continue;
    }
    std::size_t j = i;
    while (j < n && dead[j]) ++j;
    note(RemarkKind::Applied, i,
         j - i == 1 ? "第 " + std::to_string(i) + " 条四元式不可到达，删除"
                    : "第 " + std::to_string(i) + "–" + std::to_string(j - 1) +
                          " 条四元式不可到达，删除");
    for (std::size_t k = i; k < j; ++k) f.code[k] = nop_of(f.code[k]);
    any = true;
    i = j;
  }
  return any;
}

// 删除无用赋值：x := … 之后 x 不再活跃（课件“定值时不活跃”“又定值无引用”两种情况都属于此）。
// 删掉一条可能让别的赋值也变得无用，所以重复做到没有新的可删为止。
// 可能除零的 Div / Mod 即使结果无用也保留，否则会吞掉运行时错误。
bool remove_dead_assignments(const Module& m, Function& f, Notes& note) {
  bool any = false;
  std::set<std::size_t> reported;
  for (bool again = true; again;) {
    again = false;
    const FlowGraph g = build_flow_graph(f);
    const Liveness lv = live_variables(m, f, g);
    for (std::size_t i = 0; i < f.code.size(); ++i) {
      Quad& q = f.code[i];
      if (g.block_of[i] == kNoBlock || (q.op != QOp::Assign && !is_arith(q.op))) continue;
      const auto v = as_var(m, q.res);
      if (!v || lv.after[i].count(*v)) continue;
      if (q.op == QOp::Div || q.op == QOp::Mod) {
        const auto divisor = constant_of(m, q.a2);
        if (!divisor || *divisor == 0) {
          if (reported.insert(i).second)
            note(RemarkKind::Missed, i,
                 var_name(m, *v) + " 之后不再使用，但除数可能为 0，保留这条除法以免吞掉运行时错误");
          continue;
        }
      }
      note(RemarkKind::Applied, i, "删除无用赋值：" + var_name(m, *v) + " 之后不再被引用");
      q = nop_of(q);
      any = again = true;
    }
  }
  return any;
}

}  // namespace

bool compact(Function& f) {
  const std::size_t n = f.code.size();
  std::vector<bool> drop(n, false);
  for (std::size_t i = 0; i < n; ++i) drop[i] = f.code[i].op == QOp::Nop;
  // 末尾的 Nop 后面没有可以改指的位置，保留（正常情况下函数以 Ret 结尾，不会出现）。
  for (std::size_t i = n; i-- > 0 && drop[i];) drop[i] = false;
  std::vector<std::size_t> where(n + 1, 0);
  std::size_t kept = 0;
  for (std::size_t i = 0; i < n; ++i)
    if (!drop[i]) where[i] = kept++;
  if (kept == n) return false;
  where[n] = kept;
  for (std::size_t i = n; i-- > 0;)
    if (drop[i]) where[i] = where[i + 1];

  std::vector<Quad> code;
  code.reserve(kept);
  for (std::size_t i = 0; i < n; ++i) {
    if (drop[i]) continue;
    Quad q = f.code[i];
    if (is_jump(q.op) && q.res.kind == Operand::Kind::QuadIndex && q.res.value >= 0 &&
        static_cast<std::uint64_t>(q.res.value) < n)
      q.res.value = static_cast<std::int64_t>(where[static_cast<std::size_t>(q.res.value)]);
    code.push_back(q);
  }
  f.code = std::move(code);
  return true;
}

bool run_branch(Module& m, std::vector<Remark>& remarks) {
  bool changed = false;
  for (Function& f : m.functions) {
    if (has_extended_quads(f)) continue;
    Notes note("branch", f, remarks);
    for (std::size_t i = 0; i < f.code.size(); ++i) {
      Quad& q = f.code[i];
      if (is_conditional(q.op)) {
        const auto a = constant_of(m, q.a1);
        const auto b = q.op == QOp::Jz ? std::optional<std::int32_t>{0} : constant_of(m, q.a2);
        if (!a || !b) continue;
        if (holds(q.op, *a, *b)) {
          note(RemarkKind::Applied, i, "条件 " + condition_text(m, q) + " 恒成立，改为无条件跳转");
          q.op = QOp::Jmp;
          q.a1 = q.a2 = Operand::none();
        } else {
          note(RemarkKind::Applied, i, "条件 " + condition_text(m, q) + " 恒不成立，删除这条跳转");
          q = nop_of(q);
        }
        changed = true;
      } else if (q.op == QOp::Jmp) {
        const auto target = jump_target(f, q);
        if (target && *target == i + 1) {
          note(RemarkKind::Applied, i, "无条件跳转的目标就是下一条，删除");
          q = nop_of(q);
          changed = true;
        }
      }
    }
    if (compact(f)) changed = true;
  }
  return changed;
}

bool run_dce(Module& m, std::vector<Remark>& remarks) {
  bool changed = false;
  for (Function& f : m.functions) {
    if (f.code.empty() || has_extended_quads(f)) continue;
    Notes note("dce", f, remarks);
    if (remove_unreachable(f, note)) changed = true;
    if (remove_dead_assignments(m, f, note)) changed = true;
    if (compact(f)) changed = true;
  }
  return changed;
}

}  // namespace pl0::opt
