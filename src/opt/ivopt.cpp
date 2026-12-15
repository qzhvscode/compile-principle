// 循环优化：强度削弱与删除归纳变量（课件第 10 章 10.3.2、10.3.3；第十章总结 S25–S33，例 10.9、10.10）。
// 负责人 C。
//
// 对每个自然循环 L（内层先做）：
//   1. 找基本归纳变量 I（S30）：I 在 L 中的定值全是 I := I ± C（C 是常数）。B 的翻译把 i := i + 1
//      生成 (+, i, 1, t)、(:=, t, -, i) 两条，两种写法都认。call、read 可能改写 I 时 I 就不是。
//   2. 找与 I 同族的归纳变量 J = c1 * I + c2（S30）：
//        J := I * c、c * I、K * c（c 是常数）——乘法，S29 的“强度削弱 1”；
//        J := K ± x、x + K、x - K（K 是已削弱的同族归纳变量，x 是循环不变量）——加法，S29 的“强度削弱 2”。
//   3. 强度削弱（S25–S29）：前置结点里按原式算一次 J 的初值；循环中 I 每次加 C，紧跟着 J := J + c1*C；
//      原来的乘法（加法）删除。J 在循环中的引用都在它的定值之后、同一块里、中间 I 没变，离开循环后
//      也不活跃时，直接让 J 递推（课件的 T2 := T2 + 10）；否则新开临时量 s 递推，原处改成 J := s。
//   4. 删除归纳变量（S30–S32）：入口结点的控制条件 I rop X 改用同族的 J：c1 * I + c2 rop' c1 * X + c2
//      （c1 < 0 时比较方向反过来）。I 在循环中只剩自己的递归赋值、离开循环后也不活跃时，删除这些
//      赋值（S30“删除在循环出口之后不活跃的基本归纳变量”）。
//   5. 削弱后循环中再没人引用的 J（例 10.9 的 T2、T6：只被 T3、T7 引用，而它们也削弱了）
//      不生成递推赋值（S30“删除无用赋值”）。
//
// 32 位回绕下的安全规则：
//   - 强度削弱永远正确：回绕就是模 2^32 运算，递推出来的 J 与 c1 * I + c2 模 2^32 相等。
//   - 删除归纳变量要求比较结果不变，而回绕会改变大小关系，所以只在能证明不溢出时做：X、c2 是常数，
//     I 的初值是常数、只有一处递归赋值且不在内层循环中（每轮至多加一次 C，I 逐个经过 k0、k0 + C、…，
//     越不过第一个使控制条件不成立的值），由此算出 I 在这条控制条件上的全部取值，
//     c1 * I + c2 在整个范围内以及 c1 * X + c2 都不超出 32 位才改。
//     例外：= 和 <> 且 c1 是奇数时，c1 在模 2^32 下可逆，c1 * I + c2 = c1 * X + c2 当且仅当 I = X，
//     不必证明不溢出。
//   课件例 10.10 的 R := 100 + T1 中 T1 的值未知，10 * I + T1 可能溢出，本实现拒绝；
//   tests/unit/test_iv.cpp 给出了照课件改写后真的算错的输入。
#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "loop_rewrite.hpp"
#include "passes.hpp"

namespace pl0::opt {

namespace {

constexpr int kMaxRewrites = 64;
constexpr std::int64_t kMin32 = std::numeric_limits<std::int32_t>::min();
constexpr std::int64_t kMax32 = std::numeric_limits<std::int32_t>::max();
constexpr std::int64_t kCoefLimit = std::int64_t{1} << 31;    // |c1| 超过它就不再精确跟踪
constexpr std::int64_t kOffsetLimit = std::int64_t{1} << 40;  // |c2| 同上

bool fits32(std::int64_t v) { return v >= kMin32 && v <= kMax32; }

std::optional<std::int64_t> bounded(std::optional<std::int64_t> v, std::int64_t limit) {
  if (!v || *v > limit || *v < -limit) return std::nullopt;
  return v;
}

// I rop X 与 X rop' I 等价时的 rop'。
QOp mirror(QOp op) {
  switch (op) {
    case QOp::JLt: return QOp::JGt;
    case QOp::JLe: return QOp::JGe;
    case QOp::JGt: return QOp::JLt;
    case QOp::JGe: return QOp::JLe;
    default: return op;
  }
}

std::string rel_text(QOp op) {
  switch (op) {
    case QOp::JEq: return "=";
    case QOp::JNe: return "<>";
    case QOp::JLt: return "<";
    case QOp::JLe: return "<=";
    case QOp::JGt: return ">";
    case QOp::JGe: return ">=";
    default: return "?";
  }
}

bool is_relational(QOp op) {
  return op == QOp::JEq || op == QOp::JNe || op == QOp::JLt || op == QOp::JLe ||
         op == QOp::JGt || op == QOp::JGe;
}

// "3 * i"、"i"、"-i"、"3 * i + t1"
std::string affine_text(std::int64_t coef, const std::string& var, const std::string& offset) {
  std::string s = coef == 1 ? var : coef == -1 ? "-" + var : std::to_string(coef) + " * " + var;
  if (offset != "0") s += offset.front() == '-' ? " - " + offset.substr(1) : " + " + offset;
  return s;
}

std::string number_list(const std::vector<std::size_t>& xs) {
  std::string s;
  for (std::size_t k = 0; k < xs.size(); ++k) s += (k ? "、" : "") + std::to_string(xs[k]);
  return s;
}

/// I := I ± C 的一处递归赋值。def 给 I 赋值；两条写法时 add 是前面那条 (+, I, C, t)。
struct Increment {
  std::optional<std::size_t> add;
  std::size_t def = 0;
  std::int64_t step = 0;  ///< 带符号的 C
};

struct BasicIv {
  Var var;
  std::vector<Increment> incs;
};

/// 与基本归纳变量 basics[basic] 同族的 J = c1 * I + c2。
struct FamilyIv {
  std::size_t def = 0;  ///< J 的定值四元式
  Var var;              ///< J
  std::size_t basic = 0;
  bool from_basic = false;             ///< 运算对象直接是 I（不是别的同族归纳变量）
  std::int32_t coef_mod = 0;           ///< c1 模 2^32
  std::optional<std::int64_t> coef;    ///< c1 的精确值
  std::optional<std::int64_t> offset;  ///< c2 的精确值（含值未知的不变量时为空）
  std::string offset_text = "0";       ///< c2 的写法
  std::optional<std::string> fresh_reason;  ///< 不能让 J 自己递推的原因；为空时 J 自己递推
  Var keeper;                               ///< 递推的单元：J 或新临时量
  bool used = true;                         ///< 改写后循环中还有人引用 keeper
};

/// 一个循环的改写方案。
struct Plan {
  std::vector<Quad> pre;
  std::vector<bool> removed;
  std::vector<std::vector<Quad>> after;
  std::vector<std::pair<std::size_t, Quad>> replaced;
  std::vector<Remark> remarks;
};

class IvLoop {
 public:
  IvLoop(const Module& m, const Function& f, const LoopAnalysis& a, const Loop& loop,
         const std::vector<Loop>& all_loops)
      : m_(m), f_(f), a_(a), loop_(loop), all_loops_(all_loops), quads_(a.loop_quads(loop)),
        in_loop_(f.code.size(), false) {
    for (std::size_t i : quads_) in_loop_[i] = true;
  }

  /// 找归纳变量、定改写方案。没有可削弱的同族归纳变量时返回空，未优化的原因放进 notes。
  std::optional<Plan> plan(std::int64_t next_temp, std::vector<Remark>& notes) {
    find_basics();
    if (basics_.empty()) return std::nullopt;
    find_families(next_temp, notes);
    if (families_.empty()) return std::nullopt;

    Plan p;
    const std::size_t n = f_.code.size();
    p.removed.assign(n, false);
    p.after.assign(n, {});
    // 先标出改写后还有人引用、本来就要递推的，删除归纳变量时优先用它们，少留一个递推赋值
    mark_unused_keepers();
    for (std::size_t b = 0; b < basics_.size(); ++b) eliminate(b, p, notes);

    for (const FamilyIv& fam : families_) {
      const Quad& q = f_.code[fam.def];
      p.pre.push_back(Quad{q.op, q.a1, q.a2, to_operand(fam.keeper), q.prov});
      if (fam.fresh_reason)
        p.replaced.emplace_back(fam.def, Quad{QOp::Assign, to_operand(fam.keeper), {},
                                              to_operand(fam.var), q.prov});
      else
        p.removed[fam.def] = true;
      if (!fam.used) continue;
      for (const Increment& inc : basics_[fam.basic].incs) {
        const std::int32_t delta = wrap32(std::int64_t{fam.coef_mod} * inc.step);
        if (delta == 0) continue;
        p.after[inc.def].push_back(Quad{QOp::Add, to_operand(fam.keeper), Operand::constant(delta),
                                        to_operand(fam.keeper), q.prov});
      }
    }
    for (const FamilyIv& fam : families_) p.remarks.push_back(reduction_remark(fam));
    for (auto& [i, r] : eliminated_) {
      p.replaced.emplace_back(i, r.first);
      p.remarks.push_back(r.second);
    }
    return p;
  }

 private:
  // ---------- 1. 基本归纳变量 ----------

  // 第 i 条是不是 v 的递归赋值 v := v ± C。
  std::optional<Increment> increment_at(std::size_t i, Var v) const {
    const Quad& q = f_.code[i];
    if (const auto r = as_var(m_, q.res); r && *r == v) {
      if (const auto step = step_of(q, v)) return Increment{std::nullopt, i, *step};
      if (q.op == QOp::Assign && i > 0 && in_loop_[i - 1] &&
          a_.g.block_of[i - 1] == a_.g.block_of[i]) {
        const Quad& add = f_.code[i - 1];
        const auto t = as_var(m_, q.a1);
        const auto added = as_var(m_, add.res);
        if (t && t->temp && added && *added == *t)
          if (const auto step = step_of(add, v)) return Increment{i - 1, i, *step};
      }
    }
    return std::nullopt;
  }

  // q 是 (+, v, C, _)、(+, C, v, _) 或 (-, v, C, _) 时返回带符号的 C。
  std::optional<std::int64_t> step_of(const Quad& q, Var v) const {
    if (q.op != QOp::Add && q.op != QOp::Sub) return std::nullopt;
    auto is_v = [&](const Operand& x) {
      const auto w = as_var(m_, x);
      return w && *w == v;
    };
    std::optional<std::int32_t> c;
    if (is_v(q.a1))
      c = constant_of(m_, q.a2);
    else if (q.op == QOp::Add && is_v(q.a2))
      c = constant_of(m_, q.a1);
    if (!c || *c == 0) return std::nullopt;
    return q.op == QOp::Sub ? -std::int64_t{*c} : std::int64_t{*c};
  }

  void find_basics() {
    std::set<Var> candidates;
    for (std::size_t i : quads_)
      if (a_.ud[i].def) candidates.insert(*a_.ud[i].def);
    for (const Var v : candidates) {
      BasicIv b{v, {}};
      bool ok = true;
      for (std::size_t i : quads_) {
        if (!may_define(m_, f_, i, v)) continue;
        const auto inc = increment_at(i, v);
        if (!inc) {
          ok = false;
          break;
        }
        b.incs.push_back(*inc);
      }
      if (!ok || b.incs.empty()) continue;
      for (const Increment& inc : b.incs) {
        if (inc.add) increment_quads_.insert(*inc.add);
        increment_quads_.insert(inc.def);
      }
      basics_.push_back(std::move(b));
    }
  }

  std::optional<std::size_t> basic_index(Var v) const {
    for (std::size_t b = 0; b < basics_.size(); ++b)
      if (basics_[b].var == v) return b;
    return std::nullopt;
  }

  // ---------- 2. 同族归纳变量 ----------

  bool site_in_loop(std::size_t d) const { return d != kEntryDef && in_loop_[d]; }

  // x 在第 i 条处是循环不变量：常数，或定值点都在 L 外。
  bool invariant(std::size_t i, const Operand& x) const {
    if (constant_of(m_, x)) return true;
    const auto v = as_var(m_, x);
    if (!v) return false;
    const auto defs = a_.rd.defs_of(i, *v);
    return std::none_of(defs.begin(), defs.end(), [&](std::size_t d) { return site_in_loop(d); });
  }

  // x 在第 i 条处的值若在编译时已知，返回它：常数，或唯一到达定值在 L 外且是“变量 := 常数”。
  std::optional<std::int64_t> known_value(std::size_t i, const Operand& x) const {
    if (const auto c = constant_of(m_, x)) return *c;
    const auto v = as_var(m_, x);
    if (!v) return std::nullopt;
    const auto defs = a_.rd.defs_of(i, *v);
    if (defs.size() != 1 || defs[0] == kEntryDef || in_loop_[defs[0]]) return std::nullopt;
    const Quad& d = f_.code[defs[0]];
    if (d.op != QOp::Assign) return std::nullopt;
    if (const auto c = constant_of(m_, d.a1)) return *c;
    return std::nullopt;
  }

  // 已削弱且自己递推的同族归纳变量 v（循环中处处等于 c1 * I + c2）。
  std::optional<std::size_t> self_kept_family(Var v) const {
    for (std::size_t k = 0; k < families_.size(); ++k)
      if (families_[k].var == v && !families_[k].fresh_reason) return k;
    return std::nullopt;
  }

  // J 能不能自己递推；不能时返回原因。
  std::optional<std::string> fresh_reason(std::size_t j, Var J, Var I) const {
    const std::string name = var_name(m_, J);
    for (std::size_t i : quads_)
      if (i != j && may_define(m_, f_, i, J))
        return f_.code[i].op == QOp::Call
                   ? "第 " + std::to_string(i) + " 条 call 可能改写 " + name
                   : name + " 在循环中第 " + std::to_string(i) + " 条还有定值";
    if (a_.live_after(loop_, J)) return name + " 离开循环后仍活跃";
    const std::size_t block = a_.g.block_of[j];
    for (std::size_t u : quads_) {
      if (!a_.ud[u].use.count(J)) continue;
      if (a_.g.block_of[u] != block || u < j)
        return "第 " + std::to_string(u) + " 条引用的 " + name + " 不在它的定值之后的同一块里";
      for (std::size_t k = j + 1; k < u; ++k)
        if (may_define(m_, f_, k, I))
          return "第 " + std::to_string(u) + " 条引用 " + name + " 之前 " + var_name(m_, I) +
                 " 已经变了";
    }
    return std::nullopt;
  }

  void find_families(std::int64_t next_temp, std::vector<Remark>& notes) {
    for (std::size_t j : quads_) {
      const Quad& q = f_.code[j];
      if (q.op != QOp::Mul && q.op != QOp::Add && q.op != QOp::Sub) continue;
      const auto J = as_var(m_, q.res);
      if (!J || increment_quads_.count(j) || basic_index(*J) || self_kept_family(*J)) continue;

      struct Source {
        std::size_t basic;
        bool from_basic;
        std::int32_t coef_mod;
        std::optional<std::int64_t> coef, offset;
        std::string offset_text;
      };
      auto source = [&](const Operand& x) -> std::optional<Source> {
        const auto v = as_var(m_, x);
        if (!v || *v == *J) return std::nullopt;
        if (const auto b = basic_index(*v)) return Source{*b, true, 1, 1, 0, "0"};
        if (const auto k = self_kept_family(*v)) {
          const FamilyIv& K = families_[*k];
          return Source{K.basic, false, K.coef_mod, K.coef, K.offset, K.offset_text};
        }
        return std::nullopt;
      };
      bool source_first = true;
      auto src = source(q.a1);
      const Operand* other = &q.a2;
      if (!src) {
        src = source(q.a2);
        other = &q.a1;
        source_first = false;
      }
      if (!src || source(*other)) continue;
      const Var I = basics_[src->basic].var;

      FamilyIv fam;
      fam.def = j;
      fam.var = *J;
      fam.basic = src->basic;
      fam.from_basic = src->from_basic;
      if (q.op == QOp::Mul) {
        const auto c = constant_of(m_, *other);
        if (!c) {
          if (src->from_basic && invariant(j, *other))
            notes.push_back(note(RemarkKind::Missed, j,
                                 "强度削弱：" + quad_text(m_, q) + " 中 " + var_name(m_, I) +
                                     " 是基本归纳变量，但乘数 " + operand_name(m_, *other) +
                                     " 不是常数，递推的步长要先另算，暂不处理"));
          continue;
        }
        if (*c == 0 || *c == 1) continue;  // 合并已知量、代数化简已经处理
        fam.coef_mod = wrap32(std::int64_t{src->coef_mod} * *c);
        fam.coef = src->coef ? bounded(*src->coef * *c, kCoefLimit) : std::nullopt;
        fam.offset = src->offset ? bounded(*src->offset * *c, kOffsetLimit) : std::nullopt;
        fam.offset_text =
            src->offset_text == "0" ? "0" : "(" + src->offset_text + ") * " + std::to_string(*c);
      } else {
        // 加减法：只削弱“已削弱的同族归纳变量 ± 不变量”（S29 强度削弱 2）；I ± x 削弱后不省运算。
        if (src->from_basic || !invariant(j, *other)) continue;
        const auto x = known_value(j, *other);
        const std::string xs = operand_name(m_, *other);
        auto join = [&](const std::string& lhs, const char* op) {
          return lhs == "0" ? (op[0] == '-' ? "-" + xs : xs) : lhs + " " + op + " " + xs;
        };
        if (q.op == QOp::Add || source_first) {
          const bool plus = q.op == QOp::Add;
          fam.coef_mod = src->coef_mod;
          fam.coef = src->coef;
          fam.offset = src->offset && x ? bounded(*src->offset + (plus ? *x : -*x), kOffsetLimit)
                                        : std::nullopt;
          fam.offset_text = join(src->offset_text, plus ? "+" : "-");
        } else {  // x - K
          fam.coef_mod = wrap32(-std::int64_t{src->coef_mod});
          fam.coef = src->coef ? std::optional<std::int64_t>(-*src->coef) : std::nullopt;
          fam.offset = src->offset && x ? bounded(*x - *src->offset, kOffsetLimit) : std::nullopt;
          fam.offset_text = src->offset_text == "0" ? xs : xs + " - (" + src->offset_text + ")";
        }
      }
      fam.fresh_reason = fresh_reason(j, *J, I);
      if (fam.fresh_reason && q.op != QOp::Mul) continue;  // 加法改成复写加递推，不省运算
      fam.keeper = fam.fresh_reason ? Var{true, next_temp++} : *J;
      families_.push_back(std::move(fam));
    }
  }

  // ---------- 4. 删除归纳变量 ----------

  /// I 从 k0 起每轮加 step，控制条件 I rop X 为 stay_when_true 时留在循环中。
  /// 返回 I 在这条控制条件上出现过的最小、最大值；算不出（循环在 I 回绕之前不会从这里离开）时返回空。
  static std::optional<std::pair<std::int64_t, std::int64_t>> tested_range(
      std::int64_t k0, std::int64_t step, QOp rel, std::int64_t x, bool stay_when_true) {
    auto stay = [&](std::int64_t v) {
      const bool h = holds(rel, static_cast<std::int32_t>(v), static_cast<std::int32_t>(x));
      return h == stay_when_true;
    };
    if (!stay(k0)) return std::pair{k0, k0};
    // I 不回绕时最多还能加 last 次
    const std::int64_t last = step > 0 ? (kMax32 - k0) / step : (kMin32 - k0) / step;
    std::optional<std::int64_t> n;
    const bool stays_unequal = (rel == QOp::JNe) == stay_when_true;
    if (rel == QOp::JEq || rel == QOp::JNe) {
      if (!stays_unequal) {
        if (last >= 1) n = 1;  // 留在循环的条件是 I = X：下一轮 I ≠ X 就离开
      } else if ((x - k0) % step == 0 && (x - k0) / step >= 1 && (x - k0) / step <= last) {
        n = (x - k0) / step;  // 留在循环的条件是 I ≠ X：恰好走到 X 时离开
      }
    } else if (last >= 1 && !stay(k0 + last * step)) {
      std::int64_t lo = 1, hi = last;  // 单调：先满足后不满足，二分找第一次不满足
      while (lo < hi) {
        const std::int64_t mid = lo + (hi - lo) / 2;
        if (stay(k0 + mid * step))
          lo = mid + 1;
        else
          hi = mid;
      }
      n = lo;
    }
    if (!n) return std::nullopt;
    const std::int64_t end = k0 + *n * step;
    return std::pair{std::min(k0, end), std::max(k0, end)};
  }

  void eliminate(std::size_t b, Plan& p, std::vector<Remark>& notes) {
    const BasicIv& basic = basics_[b];
    const Var I = basic.var;
    const std::string name = var_name(m_, I);
    std::vector<std::size_t> family_ids;
    for (std::size_t k = 0; k < families_.size(); ++k)
      if (families_[k].basic == b) family_ids.push_back(k);
    if (family_ids.empty()) return;
    std::stable_partition(family_ids.begin(), family_ids.end(),
                          [&](std::size_t k) { return families_[k].used; });

    // 入口结点里 I 与常数比较、一边留在循环一边离开的条件跳转
    const BasicBlock& head = a_.g.blocks[loop_.header];
    std::optional<std::size_t> test;
    QOp rel = QOp::Nop;
    std::int64_t x = 0;
    for (std::size_t i = head.begin; i < head.end; ++i) {
      const Quad& q = f_.code[i];
      if (!is_relational(q.op)) continue;
      const auto l = as_var(m_, q.a1), r = as_var(m_, q.a2);
      const bool left = l && *l == I, right = r && *r == I;
      if (left == right) continue;
      const auto target = jump_target(f_, q);
      if (!target || i + 1 >= f_.code.size() || in_loop_[*target] == in_loop_[i + 1]) continue;
      const Operand& bound = left ? q.a2 : q.a1;
      const auto value = known_value(i, bound);
      if (!value) {
        notes.push_back(note(RemarkKind::Missed, i,
                             "不删除归纳变量 " + name + "：控制条件中的 " +
                                 operand_name(m_, bound) +
                                 " 不是常数，无法证明换成同族归纳变量后不溢出"));
        return;
      }
      test = i;
      rel = left ? q.op : mirror(q.op);
      x = *value;
      break;
    }
    if (!test) return;
    const Quad& tq = f_.code[*test];
    const bool stay_when_true = in_loop_[*jump_target(f_, tq)];
    const std::string cond = name + " " + rel_text(rel) + " " + std::to_string(x);
    auto refuse = [&](const std::string& why) {
      notes.push_back(note(RemarkKind::Missed, *test,
                           "不删除归纳变量 " + name + "（控制条件 " + cond + "）：" + why));
    };

    // I 在循环中只剩自己的递归赋值，离开循环后也不活跃，才能删
    if (a_.live_after(loop_, I)) return refuse(name + " 离开循环后仍活跃");
    std::set<std::size_t> own;
    for (const Increment& inc : basic.incs) {
      own.insert(inc.def);
      if (inc.add) {
        const Var t = *as_var(m_, f_.code[*inc.add].res);
        std::size_t uses = 0;
        for (const UseDef& ud : a_.ud) uses += ud.use.count(t);
        if (uses == 1) own.insert(*inc.add);
      }
    }
    for (std::size_t k : family_ids)
      if (families_[k].from_basic) own.insert(families_[k].def);
    for (std::size_t u : quads_)
      if (a_.ud[u].use.count(I) && u != *test && !own.count(u))
        return refuse(name + " 在循环中第 " + std::to_string(u) + " 条还有引用");

    // 取值范围（= / <> 且乘数为奇数时不需要）
    std::optional<std::pair<std::int64_t, std::int64_t>> range;
    std::string range_why, range_text;
    if (basic.incs.size() != 1) {
      range_why = name + " 在循环中有 " + std::to_string(basic.incs.size()) +
                  " 处递归赋值，算不出它的取值范围";
    } else if (!at_most_once_per_iteration(basic.incs[0].def)) {
      range_why = name + " 的递归赋值在内层循环中，每轮可能加好几次，算不出它的取值范围";
    } else if (a_.g.block_of[basic.incs[0].def] == loop_.header) {
      range_why = name + " 的递归赋值在控制条件之前，暂不处理";
    } else if (const auto k0 = initial_value(I); !k0) {
      range_why = name + " 进入循环时的值不是常数，算不出它的取值范围";
    } else {
      range = tested_range(*k0, basic.incs[0].step, rel, x, stay_when_true);
      if (!range)
        range_why = name + " 从 " + std::to_string(*k0) + " 起每轮加 " +
                    std::to_string(basic.incs[0].step) + "，回绕之前不会从这条控制条件离开循环";
      else
        range_text = name + " 进入循环时为 " + std::to_string(*k0) + "、每轮加 " +
                     std::to_string(basic.incs[0].step) + "，在这条控制条件上取值 " +
                     std::to_string(range->first) + "…" + std::to_string(range->second);
    }

    std::vector<std::string> overflow;
    for (std::size_t k : family_ids) {
      FamilyIv& fam = families_[k];
      const std::string formula =
          var_name(m_, fam.var) + " = " +
          affine_text(fam.coef.value_or(fam.coef_mod), name, fam.offset_text);
      if (!fam.offset) {
        overflow.push_back(formula + " 中 " + fam.offset_text + " 的值未知");
        continue;
      }
      QOp new_rel = rel;
      std::int32_t bound = 0;
      std::string why, failure;
      if (!range) {
        failure = range_why;
      } else if (!fam.coef || *fam.coef == 0) {
        failure = formula + " 的系数超出 32 位";
      } else {
        const std::int64_t c1 = *fam.coef, c2 = *fam.offset;
        const std::int64_t at_lo = c1 * range->first + c2, at_hi = c1 * range->second + c2,
                           at_x = c1 * x + c2;
        if (!fits32(at_lo) || !fits32(at_hi) || !fits32(at_x)) {
          const std::int64_t where = !fits32(at_lo) ? range->first : !fits32(at_hi) ? range->second : x;
          failure = range_text + "，" + formula + " 在 " + name + " = " + std::to_string(where) +
                    " 时超出 32 位";
        } else {
          if (c1 < 0) new_rel = mirror(rel);
          bound = static_cast<std::int32_t>(at_x);
          why = range_text + "，" + formula + " 在整个范围内和 " + name + " = " +
                std::to_string(x) + " 时都不超出 32 位，两个条件等价";
        }
      }
      if (!failure.empty()) {
        const bool odd_equality = (rel == QOp::JEq || rel == QOp::JNe) && (fam.coef_mod & 1) != 0;
        if (!odd_equality) {
          overflow.push_back(failure);
          continue;
        }
        // = 和 <> 且乘数为奇数：c1 在模 2^32 下可逆，不必证明不溢出
        bound = wrap32(std::int64_t{fam.coef_mod} * x + *fam.offset);
        why = "乘数 " + std::to_string(fam.coef_mod) + " 是奇数，在 32 位回绕下可逆，" +
              var_name(m_, fam.keeper) + " " + rel_text(rel) + " " + std::to_string(bound) +
              " 当且仅当 " + cond + "，不必证明不溢出";
      }

      fam.used = true;
      const Quad rewritten{new_rel, to_operand(fam.keeper), Operand::constant(bound), tq.res,
                           tq.prov};
      std::vector<std::size_t> deleted;
      for (const Increment& inc : basic.incs) {
        p.removed[inc.def] = true;
        deleted.push_back(inc.def);
        if (inc.add && own.count(*inc.add)) {
          p.removed[*inc.add] = true;
          deleted.push_back(*inc.add);
        }
      }
      std::sort(deleted.begin(), deleted.end());
      const std::string text =
          "删除归纳变量：控制条件 " + cond + " 改用同族归纳变量 " + formula + "，写成 " +
          var_name(m_, fam.keeper) + " " + rel_text(new_rel) + " " + std::to_string(bound) + "（" +
          why + "）。" + name + " 离开循环后不再活跃，循环中只剩自己的递归赋值，删除第 " +
          number_list(deleted) + " 条（课件 S30–S32）";
      eliminated_.emplace_back(*test, std::pair{rewritten, note(RemarkKind::Applied, *test, text)});
      return;
    }
    std::string why;
    for (std::size_t k = 0; k < overflow.size(); ++k) why += (k ? "；" : "") + overflow[k];
    refuse("无法证明换成同族归纳变量后不溢出：" + why);
  }

  // 第 d 条不在 L 的内层循环中：从入口走到回边不会经过它两次，每轮至多执行一次。
  bool at_most_once_per_iteration(std::size_t d) const {
    const std::size_t block = a_.g.block_of[d];
    for (const Loop& inner : all_loops_)
      if (inner.header != loop_.header && loop_.contains[inner.header] && inner.contains[block])
        return false;
    return true;
  }

  // I 进入循环时的值：循环外到达入口的定值只有一个，且是 I := 常数。
  std::optional<std::int64_t> initial_value(Var I) const {
    const std::size_t h = a_.header_quad(loop_);
    std::optional<std::size_t> outside;
    for (std::size_t d : a_.rd.defs_of(h, I)) {
      if (site_in_loop(d)) continue;
      if (outside || d == kEntryDef) return std::nullopt;
      outside = d;
    }
    if (!outside || f_.code[*outside].op != QOp::Assign) return std::nullopt;
    if (const auto c = constant_of(m_, f_.code[*outside].a1)) return *c;
    return std::nullopt;
  }

  // ---------- 5. 削弱后没人引用的不再递推 ----------

  void mark_unused_keepers() {
    std::set<std::size_t> family_defs;
    for (const FamilyIv& fam : families_) family_defs.insert(fam.def);
    for (std::size_t k = 0; k < families_.size(); ++k) {
      FamilyIv& fam = families_[k];
      if (fam.fresh_reason) continue;
      fam.used = false;
      for (std::size_t u : quads_)
        if (a_.ud[u].use.count(fam.var) && !family_defs.count(u)) fam.used = true;
    }
  }

  // ---------- 备注 ----------

  Remark note(RemarkKind kind, std::size_t i, std::string text) const {
    return Remark{kind, "iv", f_.proc, static_cast<std::uint32_t>(i), f_.code[i].prov,
                  std::move(text)};
  }

  Remark reduction_remark(const FamilyIv& fam) const {
    const Quad& q = f_.code[fam.def];
    const BasicIv& basic = basics_[fam.basic];
    const std::string I = var_name(m_, basic.var), J = var_name(m_, fam.var),
                      K = var_name(m_, fam.keeper);
    const std::string formula = J + " = " + affine_text(fam.coef.value_or(fam.coef_mod), I,
                                                         fam.offset_text);
    std::set<std::int64_t> steps;
    for (const Increment& inc : basic.incs) steps.insert(inc.step);
    std::string text = q.op == QOp::Mul ? "强度削弱：" : "强度削弱（加法）：";
    text += quad_text(m_, q) + " 中 " + J + " 与基本归纳变量 " + I + " 同族（" + formula + "）。";
    text += "前置结点里按原式算一次初值，";
    if (steps.size() == 1)
      text += "循环中 " + I + " 每次加 " + std::to_string(*steps.begin()) + "，" + K + " 跟着加 " +
              std::to_string(wrap32(std::int64_t{fam.coef_mod} * *steps.begin()));
    else
      text += "循环中 " + I + " 每次加 C，" + K + " 跟着加 " + std::to_string(fam.coef_mod) + " * C";
    text += q.op == QOp::Mul ? "，乘法改成加法" : "，加法提到循环外";
    if (fam.fresh_reason)
      text += "。" + *fam.fresh_reason + "，不能让 " + J + " 自己递推，新开临时量 " + K +
              " 递推，原处改成 " + J + " := " + K;
    if (!fam.used)
      text += "。削弱后循环中不再有人引用 " + J + "，不生成递推赋值（删除无用赋值）";
    text += q.op == QOp::Mul ? "（课件 S25–S29，例 10.9）" : "（课件 S27、S29：对加法的强度削弱即代码外提）";
    return note(RemarkKind::Applied, fam.def, text);
  }

  const Module& m_;
  const Function& f_;
  const LoopAnalysis& a_;
  const Loop& loop_;
  const std::vector<Loop>& all_loops_;
  std::vector<std::size_t> quads_;
  std::vector<bool> in_loop_;
  std::vector<BasicIv> basics_;
  std::set<std::size_t> increment_quads_;
  std::vector<FamilyIv> families_;
  std::vector<std::pair<std::size_t, std::pair<Quad, Remark>>> eliminated_;
};

// 找一个能削弱的循环做一次改写。什么都做不了时把“未优化”备注放进 missed。
bool reduce_once(const Module& m, Function& f, std::vector<Remark>& out,
                 std::vector<Remark>& missed) {
  const LoopAnalysis a(m, f);
  const auto loops = natural_loops(a.g, a.dom);
  for (const Loop& loop : loops) {
    IvLoop iv(m, f, a, loop, loops);
    std::vector<Remark> notes;
    auto p = iv.plan(first_free_temp(f), notes);
    if (!p) {
      missed.insert(missed.end(), notes.begin(), notes.end());
      continue;
    }
    if (const auto reason = preheader_obstacle(f, a, loop)) {
      missed.push_back(Remark{RemarkKind::Missed, "iv", f.proc,
                              static_cast<std::uint32_t>(a.header_quad(loop)),
                              f.code[a.header_quad(loop)].prov,
                              "循环（入口 " + block_name(loop.header) + "）有可削弱的归纳变量，但" +
                                  *reason});
      continue;
    }
    out.insert(out.end(), p->remarks.begin(), p->remarks.end());
    out.insert(out.end(), notes.begin(), notes.end());
    std::vector<bool> in_loop(f.code.size());
    for (std::size_t i = 0; i < f.code.size(); ++i) in_loop[i] = a.in_loop(loop, i);
    for (auto& [i, q] : p->replaced) f.code[i] = q;
    rewrite_loop(f, a.header_quad(loop), p->pre, in_loop, p->removed, p->after);
    return true;
  }
  return false;
}

}  // namespace

bool run_iv(Module& m, std::vector<Remark>& remarks) {
  bool changed = false;
  for (Function& f : m.functions) {
    if (f.code.empty() || has_extended_quads(f)) continue;
    for (int k = 0; k < kMaxRewrites; ++k) {
      std::vector<Remark> missed;
      if (!reduce_once(m, f, remarks, missed)) {
        remarks.insert(remarks.end(), missed.begin(), missed.end());
        break;
      }
      changed = true;
    }
  }
  return changed;
}

}  // namespace pl0::opt
