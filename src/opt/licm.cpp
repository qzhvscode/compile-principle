// 循环优化：代码外提（课件第 10 章 10.3.1；第十章总结 S19–S24；教材 P290）。负责人 C。
//
// 对每个自然循环 L（内层先做）：
//   1. 查找不变运算（S23）：运算对象都是常数，或定值点都在 L 外，
//      或只有一个到达定值且它已标记为不变运算；反复标记到没有新的为止。
//   2. 对每个不变运算 s：A := B op C，检查（S24）
//      条件①：(i) s 所在结点是 L 所有出口结点的必经结点；(ii) A 在 L 中其他地方未再定值；
//             (iii) L 中所有 A 的引用点只有 s 中 A 的定值才能到达；
//      条件②：A 离开 L 后不再活跃，并且 (ii)、(iii) 成立。
//   3. 按标记顺序把满足①或②的 s 提到 L 的前置结点；运算对象在 L 中定值的，
//      只有那个定值已经外提，s 才能外提。
// 课件的三个反例（S19 条件 1、S21 条件 2、S22 条件 3）原样写在 tests/unit/test_licm.cpp。
//
// 另外两条安全规则：除数可能为 0 的 Div / Mod 不外提（循环可能一次都不执行）；
// call 视为可能改写全部变量（被调过程可能嵌套在本过程里，改本过程的局部量）。
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cfg.hpp"
#include "liveness.hpp"
#include "loops.hpp"
#include "passes.hpp"
#include "reaching.hpp"

namespace pl0::opt {

namespace {

constexpr int kMaxMotions = 64;

struct Analysis {
  FlowGraph g;
  Dominators dom;
  ReachingDefs rd;
  Liveness lv;
  std::vector<UseDef> ud;

  Analysis(const Module& m, const Function& f)
      : g(build_flow_graph(f)), dom(dominators(g)), rd(reaching_definitions(m, f, g)),
        lv(live_variables(m, f, g)) {
    ud.reserve(f.code.size());
    for (const Quad& q : f.code) ud.push_back(use_def(m, f, q));
  }
};

std::string block_name(std::size_t b) { return "B" + std::to_string(b); }

class LoopMotion {
 public:
  LoopMotion(const Module& m, const Function& f, const Analysis& a, const Loop& loop)
      : m_(m), f_(f), a_(a), loop_(loop) {
    for (std::size_t b : loop.blocks)
      for (std::size_t i = a.g.blocks[b].begin; i < a.g.blocks[b].end; ++i) quads_.push_back(i);
  }

  /// 入口四元式下标。
  std::size_t header_quad() const { return a_.g.blocks[loop_.header].begin; }

  bool in_loop(std::size_t i) const {
    const std::size_t b = a_.g.block_of[i];
    return b != kNoBlock && loop_.contains[b];
  }

  /// 能不能在入口前放前置结点；不能时返回原因。
  std::optional<std::string> cannot_place_preheader() const {
    const std::size_t h = header_quad();
    if (h == 0) return "循环入口是过程的第一条四元式，前面放不下前置结点";
    for (std::size_t i : quads_)
      if (f_.code[i].op == QOp::Ret) return "循环中有 ret，暂不处理";
    const QOp prev = f_.code[h - 1].op;
    if (in_loop(h - 1) && prev != QOp::Jmp && prev != QOp::Ret)
      return "入口前一条在循环中且顺序流入入口，前置结点会被每轮循环执行，暂不处理";
    return std::nullopt;
  }

  /// 第 1 步：按课件 S23 标记不变运算，返回标记顺序。
  std::vector<std::size_t> find_invariants() {
    invariant_.assign(f_.code.size(), false);
    std::vector<std::size_t> order;
    for (bool changed = true; changed;) {
      changed = false;
      for (std::size_t i : quads_) {
        const Quad& q = f_.code[i];
        if (invariant_[i] || !(is_arith(q.op) || q.op == QOp::Assign) || !as_var(m_, q.res))
          continue;
        if (operand_invariant(i, q.a1) && operand_invariant(i, q.a2)) {
          invariant_[i] = true;
          order.push_back(i);
          changed = true;
        }
      }
    }
    return order;
  }

  enum class Action { Keep, Hoist, Split };
  struct Verdict {
    Action action = Action::Keep;
    std::string message;
  };

  /// 第 2 步：检查不变运算 s 能否外提。moved 是已经决定外提的不变运算；
  /// temp 是 Split 时新临时量的名字。
  Verdict judge(std::size_t s, const std::vector<bool>& moved, const std::string& temp) const {
    const Quad& q = f_.code[s];
    const Var a = *as_var(m_, q.res);
    const std::string name = var_name(m_, a);

    // (i) s 所在结点是否是所有出口结点的必经结点
    std::optional<std::size_t> undominated_exit;
    for (std::size_t e : loop_.exits)
      if (!a_.dom[e][a_.g.block_of[s]]) {
        undominated_exit = e;
        break;
      }
    // (ii) A 在 L 中其他地方是否还有定值（call 可能改写变量，也算）
    std::optional<std::size_t> other_def;
    for (std::size_t i : quads_)
      if (i != s && may_define(m_, f_, i, a)) {
        other_def = i;
        break;
      }
    // (iii) L 中 A 的每个引用点，到达的定值是否只有 s
    std::optional<std::size_t> other_reach;
    for (std::size_t i : quads_) {
      if (!a_.ud[i].use.count(a)) continue;
      const auto defs = a_.rd.defs_of(i, a);
      if (defs.size() != 1 || defs[0] != s) {
        other_reach = i;
        break;
      }
    }
    // A 离开 L 后是否活跃：看每条出循环的边的目标结点入口
    bool live_after = false;
    for (std::size_t b : loop_.blocks)
      for (std::size_t t : a_.g.blocks[b].succ)
        if (!loop_.contains[t] && a_.lv.in[t].count(a)) live_after = true;
    // 除数可能为 0
    bool may_trap = false;
    if (q.op == QOp::Div || q.op == QOp::Mod) {
      const auto divisor = constant_of(m_, q.a2);
      may_trap = !divisor || *divisor == 0;
    }
    // 第 3 步：运算对象在 L 中的定值必须已经外提
    std::optional<std::string> pending;
    for (const Operand* x : {&q.a1, &q.a2}) {
      const auto v = as_var(m_, *x);
      if (!v) continue;
      const auto defs = a_.rd.defs_of(s, *v);
      const bool defined_in_loop =
          std::any_of(defs.begin(), defs.end(), [&](std::size_t d) { return site_in_loop(d); });
      if (defined_in_loop && !(defs.size() == 1 && moved[defs[0]])) pending = var_name(m_, *v);
    }

    const bool cond1 = !undominated_exit && !other_def && !other_reach;
    const bool cond2 = !live_after && !other_def && !other_reach;
    const std::string what = quad_text(m_, q) + " 是循环（入口 " + block_name(loop_.header) +
                             "）的不变运算";
    Verdict v;
    if ((cond1 || cond2) && !may_trap && !pending) {
      v.action = Action::Hoist;
      v.message = "代码外提：" + what + "，提到前置结点。" +
                  (cond1 ? "满足条件①：所在结点 " + block_name(a_.g.block_of[s]) +
                               " 是全部出口结点的必经结点"
                         : "满足条件②：" + name + " 离开循环后不再活跃") +
                  "，" + name + " 在循环中只有这一处定值，循环中 " + name + " 的引用只有它能到达";
      return v;
    }
    std::vector<std::string> why;
    if (undominated_exit && live_after)
      why.push_back("所在结点 " + block_name(a_.g.block_of[s]) + " 不是出口结点 " +
                    block_name(*undominated_exit) + " 的必经结点（条件①(i)），而且 " + name +
                    " 离开循环后仍活跃（条件②）");
    if (other_def)
      why.push_back(f_.code[*other_def].op == QOp::Call
                        ? "第 " + std::to_string(*other_def) + " 条 call 可能改写 " + name +
                              "（条件①(ii)）"
                        : name + " 在循环中第 " + std::to_string(*other_def) +
                              " 条还有定值（条件①(ii)）");
    if (other_reach)
      why.push_back("循环中第 " + std::to_string(*other_reach) + " 条引用的 " + name +
                    " 还能由别的定值到达（条件①(iii)）");
    // 课件之外的扩展：三个条件管的是对 A 的赋值。运算 B op C 本身不变、不会陷入时，
    // 只把运算提到前置结点存入新临时量，原处改成 A := 新临时量。新临时量只在原处引用一次，
    // 循环中没有别的定值，离开循环后也不活跃，对它三个条件都成立。
    if (is_arith(q.op) && !may_trap && !pending) {
      v.action = Action::Split;
      v.message = "代码外提（新临时量）：" + what + "，但对 " + name + " 的赋值不能外提：";
      for (std::size_t k = 0; k < why.size(); ++k) v.message += (k ? "；" : "") + why[k];
      v.message += "。只把运算提到前置结点存入 " + temp + "，原处改成 " + name + " := " + temp +
                   "（课件条件之外的扩展：" + temp + " 只在原处引用，三个条件对它都成立）";
      return v;
    }
    if (may_trap)
      why.push_back("除数可能为 0，循环可能一次都不执行，外提会凭空产生运行时错误");
    if (pending) why.push_back("运算对象 " + *pending + " 在循环中的定值没有外提");
    v.message = what + "，但不能外提：";
    for (std::size_t k = 0; k < why.size(); ++k) v.message += (k ? "；" : "") + why[k];
    return v;
  }

 private:
  bool site_in_loop(std::size_t d) const { return d != kEntryDef && in_loop(d); }

  bool operand_invariant(std::size_t i, const Operand& x) const {
    if (x.kind == Operand::Kind::None || constant_of(m_, x)) return true;
    const auto v = as_var(m_, x);
    if (!v) return false;
    const auto defs = a_.rd.defs_of(i, *v);
    if (std::none_of(defs.begin(), defs.end(), [&](std::size_t d) { return site_in_loop(d); }))
      return true;  // 定值点都在 L 外
    return defs.size() == 1 && invariant_[defs[0]];  // 唯一到达定值已标记为不变运算
  }

  const Module& m_;
  const Function& f_;
  const Analysis& a_;
  const Loop& loop_;
  std::vector<std::size_t> quads_;  ///< 循环中的四元式下标，按块升序
  std::vector<bool> invariant_;
};

// 在入口 h 之前插入前置结点 pre，并删除 is_moved 标记的四元式。
// 循环外跳到入口的跳转改跳前置结点；循环内的（回边）仍跳入口。Label 目标一并改成下标。
void hoist(Function& f, std::size_t h, const std::vector<Quad>& pre,
           const std::vector<bool>& is_moved, const std::vector<bool>& in_loop) {
  const std::size_t n = f.code.size();
  std::vector<std::optional<std::size_t>> target(n);
  for (std::size_t i = 0; i < n; ++i) target[i] = jump_target(f, f.code[i]);

  std::vector<Quad> code;
  code.reserve(n + pre.size());
  std::vector<std::size_t> where(n + 1, 0);
  std::size_t preheader = 0;
  for (std::size_t i = 0; i < n; ++i) {
    if (i == h) {
      preheader = code.size();
      code.insert(code.end(), pre.begin(), pre.end());
    }
    if (is_moved[i]) continue;
    where[i] = code.size();
    code.push_back(f.code[i]);
  }
  where[n] = code.size();
  for (std::size_t i = n; i-- > 0;)
    if (is_moved[i]) where[i] = where[i + 1];

  for (std::size_t i = 0; i < n; ++i) {
    if (is_moved[i] || !target[i]) continue;
    const std::size_t t = *target[i];
    const std::size_t to = t == h && !in_loop[i] ? preheader : where[t];
    code[where[i]].res = Operand::quad_index(static_cast<std::uint32_t>(to));
  }
  f.code = std::move(code);
}

// 本函数还没用过的最小临时量编号。
std::int64_t first_free_temp(const Function& f) {
  std::int64_t next = 0;
  for (const Quad& q : f.code)
    for (const Operand* x : {&q.a1, &q.a2, &q.res})
      if (x->kind == Operand::Kind::Temp) next = std::max(next, x->value + 1);
  return next;
}

// 找一个能外提的循环做一次外提。什么都提不了时把“未优化”备注放进 missed。
bool motion_once(const Module& m, Function& f, std::vector<Remark>& applied,
                 std::vector<Remark>& missed) {
  const Analysis a(m, f);
  const auto loops = natural_loops(a.g, a.dom);
  auto remark = [&](std::vector<Remark>& out, RemarkKind kind, std::size_t i, std::string text) {
    out.push_back(Remark{kind, "licm", f.proc, static_cast<std::uint32_t>(i), f.code[i].prov,
                         std::move(text)});
  };
  for (const Loop& loop : loops) {
    LoopMotion lm(m, f, a, loop);
    const auto order = lm.find_invariants();
    if (order.empty()) continue;
    if (const auto reason = lm.cannot_place_preheader()) {
      remark(missed, RemarkKind::Missed, lm.header_quad(),
             "循环（入口 " + block_name(loop.header) + "）有不变运算，但" + *reason);
      continue;
    }
    std::int64_t next_temp = first_free_temp(f);
    std::vector<bool> moved(f.code.size(), false);
    std::vector<Quad> pre;                                 // 前置结点的四元式
    std::vector<std::pair<std::size_t, Quad>> rewrites;    // Split：原处改成 A := 新临时量
    std::vector<std::pair<std::size_t, LoopMotion::Verdict>> verdicts;
    for (std::size_t s : order) {
      const Operand temp = Operand::temp(next_temp);
      auto verdict = lm.judge(s, moved, operand_name(m, temp));
      if (verdict.action == LoopMotion::Action::Hoist) {
        moved[s] = true;
        pre.push_back(f.code[s]);
      } else if (verdict.action == LoopMotion::Action::Split) {
        Quad compute = f.code[s];
        compute.res = temp;
        pre.push_back(compute);
        rewrites.emplace_back(s, Quad{QOp::Assign, temp, {}, f.code[s].res, f.code[s].prov});
        ++next_temp;
      }
      verdicts.emplace_back(s, std::move(verdict));
    }
    if (pre.empty()) {
      for (auto& [s, v] : verdicts) remark(missed, RemarkKind::Missed, s, std::move(v.message));
      continue;
    }
    for (auto& [s, v] : verdicts)
      if (v.action != LoopMotion::Action::Keep)
        remark(applied, RemarkKind::Applied, s, std::move(v.message));
    std::vector<bool> in_loop(f.code.size());
    for (std::size_t i = 0; i < f.code.size(); ++i) in_loop[i] = lm.in_loop(i);
    for (auto& [s, q] : rewrites) f.code[s] = q;
    hoist(f, lm.header_quad(), pre, moved, in_loop);
    return true;
  }
  return false;
}

}  // namespace

bool run_licm(Module& m, std::vector<Remark>& remarks) {
  bool changed = false;
  for (Function& f : m.functions) {
    if (f.code.empty()) continue;
    for (int k = 0; k < kMaxMotions; ++k) {
      std::vector<Remark> missed;
      if (!motion_once(m, f, remarks, missed)) {
        remarks.insert(remarks.end(), missed.begin(), missed.end());
        break;
      }
      changed = true;
    }
  }
  return changed;
}

std::string dump_loop_analysis(const Module& m, std::size_t index) {
  const Function& f = m.functions.at(index);
  const FlowGraph g = build_flow_graph(f);
  const Dominators dom = dominators(g);
  return dump_flow_graph(g) + "必经结点：\n" + dump_dominators(dom) + "循环：\n" +
         dump_loops(natural_loops(g, dom));
}

}  // namespace pl0::opt
