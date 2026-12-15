/*
 * 程序名：licm.cpp
 * 所属模块：代码优化（C 负责）
 * 功能：代码外提（循环不变运算外提）。把循环里每轮结果都一样的运算提到循环前面的前置结点，
 *       只算一次。能不能提，按课件的三个条件检查；不能提的写备注说明卡在哪个条件上。
 * 对应课件：第 10 章 10.3.1 代码外提；第十章总结 S19–S24；教材 P290
 * 主要函数：run_licm         licm pass 的入口
 *           motion_once      找一个能外提的循环，做一次外提
 *           find_invariants  第 1 步，找循环里的不变运算（S23）
 *           judge            第 2 步，检查一个不变运算能不能外提（S24 的条件①②）
 * 输入：四元式（Module）
 * 输出：原地改写后的四元式、优化备注
 * 作者：刘通良（C）    日期：2026-12-14
 */
//
// 做法：对每个自然循环 L（内层先做）：
//   1. 找不变运算（S23）：运算对象都是常数，或者定值点都在 L 外，
//      或者只有一个到达定值而且它已经标记为不变运算；反复标记，直到没有新的为止。
//   2. 对每个不变运算 s：A := B op C，检查（S24）
//      条件①：(i) s 所在结点是 L 所有出口结点的必经结点；(ii) A 在 L 中别的地方没有定值；
//             (iii) L 中所有对 A 的引用，只有 s 这一处定值能到达；
//      条件②：A 离开 L 以后不再活跃，并且 (ii)、(iii) 成立。
//   3. 按标记的顺序，把满足①或②的 s 提到 L 的前置结点。运算对象在 L 里有定值的，
//      要那个定值已经外提了，s 才能外提。
// 课件的三个反例（S19 条件(i)、S21 条件(ii)、S22 条件(iii)）原样写在 tests/unit/test_licm.cpp 里。
//
// 另外两条安全规则：除数可能为 0 的除法不外提（循环可能一次都不执行）；
// call 当成可能改写全部变量（被调过程可能嵌套在本过程里，改本过程的局部量）。
#include <string>
#include <vector>

#include "loop_rewrite.hpp"
#include "passes.hpp"

namespace pl0::opt {

const int kMaxMotions = 64;  // 一个过程最多外提这么多次，防止出错时死循环

// 对一个不变运算的处理办法
enum MotionAction {
  MOVE_KEEP,   // 不动
  MOVE_HOIST,  // 整条提到前置结点
  MOVE_SPLIT   // 只把运算提出去，存进新临时量（课件以外的扩展，见 judge）
};

struct Verdict {
  MotionAction action = MOVE_KEEP;
  std::string message;  // 备注的内容
};

// 处理一个循环时要用到的东西
struct MotionState {
  const Module* m = nullptr;
  const Function* f = nullptr;
  const LoopAnalysis* a = nullptr;
  const Loop* loop = nullptr;
  std::vector<std::size_t> quads;  // 循环里的四元式下标，从小到大
  std::vector<bool> invariant;     // invariant[i]：第 i 条已经标记为不变运算
};

// 定值点 d 在不在循环里（入口定值不在）
static bool site_in_loop(const MotionState& s, std::size_t d) {
  return d != kEntryDef && s.a->in_loop(*s.loop, d);
}

// 运算对象 x 在第 i 条处是不是不变的（课件 S23 的三种情况）
static bool operand_invariant(const MotionState& s, std::size_t i, const Operand& x) {
  int c = 0;
  if (x.kind == Operand::Kind::None || constant_of(*s.m, x, c)) return true;  // 没有或者是常数
  Var v;
  if (!as_var(*s.m, x, v)) return false;
  std::vector<std::size_t> defs = s.a->rd.defs_of(i, v);
  bool defined_in_loop = false;
  for (std::size_t d : defs) {
    if (site_in_loop(s, d)) defined_in_loop = true;
  }
  if (!defined_in_loop) return true;                 // 定值点都在循环外
  return defs.size() == 1 && s.invariant[defs[0]];  // 唯一的到达定值已经是不变运算
}

/*
 * 函数：find_invariants
 * 功能：找出循环里的不变运算（课件 S23）
 * 输入：s 当前循环的状态
 * 输出：不变运算的下标，按标记的先后排；同时填好 s.invariant
 * 实现思想：一条运算或赋值，它的运算对象都“不变”（常数、定值点都在循环外、
 *           或者唯一的到达定值已经标记过），就标记它。一轮标记完可能产生新的机会，
 *           所以反复扫，直到一轮下来没有新标记的为止
 */
static std::vector<std::size_t> find_invariants(MotionState& s) {
  s.invariant.assign(s.f->code.size(), false);
  std::vector<std::size_t> order;
  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t i : s.quads) {
      const Quad& q = s.f->code[i];
      if (s.invariant[i]) continue;
      if (!is_arith(q.op) && q.op != QOp::Assign) continue;
      Var r;
      if (!as_var(*s.m, q.res, r)) continue;
      if (operand_invariant(s, i, q.a1) && operand_invariant(s, i, q.a2)) {
        s.invariant[i] = true;
        order.push_back(i);
        changed = true;
      }
    }
  }
  return order;
}

// 把几条原因用“；”连起来
static std::string join_reasons(const std::vector<std::string>& why) {
  std::string text;
  for (std::size_t k = 0; k < why.size(); k++) {
    if (k > 0) text += "；";
    text += why[k];
  }
  return text;
}

/*
 * 函数：judge
 * 功能：检查不变运算 s：A := B op C 能不能外提（课件 S24）
 * 输入：st 当前循环的状态；s 不变运算的下标；moved[i] 第 i 条是否已经决定外提；
 *       temp 要新开临时量时它的名字
 * 输出：Verdict：怎么处理，以及备注的内容
 * 实现思想：逐个检查三个条件：(i) s 所在结点是不是每个出口结点的必经结点；
 *           (ii) A 在循环里有没有别的定值（call 也算）；(iii) 循环里引用 A 的地方，
 *           到达的定值是不是只有 s。条件① = (i)(ii)(iii)，条件② = A 离开循环后不活跃 + (ii)(iii)。
 *           另外还要求：除数不能可能为 0，运算对象在循环里的定值已经外提。
 *           对 A 的赋值不能外提时，如果运算本身不变，就只把运算提出去，存进新临时量
 */
static Verdict judge(const MotionState& st, std::size_t s, const std::vector<bool>& moved,
                     const std::string& temp) {
  const Module& m = *st.m;
  const Function& f = *st.f;
  const LoopAnalysis& a = *st.a;
  const Loop& loop = *st.loop;
  const Quad& q = f.code[s];
  Var A;
  as_var(m, q.res, A);
  std::string name = var_name(m, A);
  std::size_t block = a.g.block_of[s];

  // (i) s 所在结点是不是所有出口结点的必经结点
  bool has_undominated = false;
  std::size_t undominated_exit = 0;
  for (std::size_t e : loop.exits) {
    if (!a.dom[e][block]) {
      has_undominated = true;
      undominated_exit = e;
      break;
    }
  }
  // (ii) A 在循环里别的地方还有没有定值（call 可能改写变量，也算）
  bool has_other_def = false;
  std::size_t other_def = 0;
  for (std::size_t i : st.quads) {
    if (i != s && may_define(m, f, i, A)) {
      has_other_def = true;
      other_def = i;
      break;
    }
  }
  // (iii) 循环里引用 A 的地方，到达的定值是不是只有 s
  bool has_other_reach = false;
  std::size_t other_reach = 0;
  for (std::size_t i : st.quads) {
    if (a.ud[i].use.count(A) == 0) continue;
    std::vector<std::size_t> defs = a.rd.defs_of(i, A);
    if (defs.size() != 1 || defs[0] != s) {
      has_other_reach = true;
      other_reach = i;
      break;
    }
  }
  // A 离开循环后是不是还活跃
  bool live_after = a.live_after(loop, A);
  // 除数可能为 0
  bool may_trap = false;
  if (q.op == QOp::Div || q.op == QOp::Mod) {
    int divisor = 0;
    may_trap = !constant_of(m, q.a2, divisor) || divisor == 0;
  }
  // 第 3 步：运算对象在循环里的定值必须已经外提
  bool has_pending = false;
  std::string pending;
  const Operand* operands[2] = {&q.a1, &q.a2};
  for (int k = 0; k < 2; k++) {
    Var v;
    if (!as_var(m, *operands[k], v)) continue;
    std::vector<std::size_t> defs = a.rd.defs_of(s, v);
    bool defined_in_loop = false;
    for (std::size_t d : defs) {
      if (site_in_loop(st, d)) defined_in_loop = true;
    }
    if (!defined_in_loop) continue;  // 定值都在循环外，不用等
    // 在循环里有定值：要它是唯一的到达定值、而且已经决定外提了才行
    // （先判断 defined_in_loop 再看 moved，不然 defs[0] 可能是入口定值，下标越界）
    bool already_moved = (defs.size() == 1 && moved[defs[0]]);
    if (!already_moved) {
      has_pending = true;
      pending = var_name(m, v);
    }
  }

  bool cond1 = !has_undominated && !has_other_def && !has_other_reach;
  bool cond2 = !live_after && !has_other_def && !has_other_reach;
  std::string what = quad_text(m, q) + " 是循环（入口 " + block_name(loop.header) + "）的不变运算";
  Verdict v;

  // 满足条件①或②，可以整条外提
  if ((cond1 || cond2) && !may_trap && !has_pending) {
    v.action = MOVE_HOIST;
    v.message = "代码外提：" + what + "，提到前置结点。";
    if (cond1) {
      v.message += "满足条件①：所在结点 " + block_name(block) + " 是全部出口结点的必经结点";
    } else {
      v.message += "满足条件②：" + name + " 离开循环后不再活跃";
    }
    v.message += "，" + name + " 在循环中只有这一处定值，循环中 " + name + " 的引用只有它能到达";
    return v;
  }

  // 不能整条外提，记下原因
  std::vector<std::string> why;
  if (has_undominated && live_after) {
    why.push_back("所在结点 " + block_name(block) + " 不是出口结点 " + block_name(undominated_exit) +
                  " 的必经结点（条件①(i)），而且 " + name + " 离开循环后仍活跃（条件②）");
  }
  if (has_other_def) {
    if (f.code[other_def].op == QOp::Call) {
      why.push_back("第 " + std::to_string(other_def) + " 条 call 可能改写 " + name + "（条件①(ii)）");
    } else {
      why.push_back(name + " 在循环中第 " + std::to_string(other_def) + " 条还有定值（条件①(ii)）");
    }
  }
  if (has_other_reach) {
    why.push_back("循环中第 " + std::to_string(other_reach) + " 条引用的 " + name +
                  " 还能由别的定值到达（条件①(iii)）");
  }

  // 课件以外的扩展：三个条件管的是对 A 的赋值。运算 B op C 本身不变、不会出错时，
  // 只把运算提到前置结点存进新临时量，原处改成 A := 新临时量。新临时量只在原处引用一次，
  // 循环里没有别的定值，离开循环后也不活跃，对它三个条件都成立
  if (is_arith(q.op) && !may_trap && !has_pending) {
    v.action = MOVE_SPLIT;
    v.message = "代码外提（新临时量）：" + what + "，但对 " + name + " 的赋值不能外提：" +
                join_reasons(why) + "。只把运算提到前置结点存入 " + temp + "，原处改成 " + name +
                " := " + temp + "（课件条件之外的扩展：" + temp + " 只在原处引用，三个条件对它都成立）";
    return v;
  }

  if (may_trap) why.push_back("除数可能为 0，循环可能一次都不执行，外提会凭空产生运行时错误");
  if (has_pending) why.push_back("运算对象 " + pending + " 在循环中的定值没有外提");
  v.message = what + "，但不能外提：" + join_reasons(why);
  return v;
}

/*
 * 函数：motion_once
 * 功能：从内层循环开始，找一个能外提的循环，做一次外提
 * 输入：m 整个程序；f 一个过程（会被改写）；applied 存放“已优化”备注；
 *       missed 存放“没优化”备注（只在这次一处都没提成时才会用到）
 * 输出：做了外提返回 true
 * 实现思想：对每个循环先找不变运算，再逐个用 judge 判断；能提的放进前置结点，
 *           最后调用 rewrite_loop 生成新的四元式。改完一个循环就返回，
 *           因为四元式变了，分析结果要重新算
 */
static bool motion_once(const Module& m, Function& f, std::vector<Remark>& applied,
                        std::vector<Remark>& missed) {
  LoopAnalysis a(m, f);
  std::vector<Loop> loops = natural_loops(a.g, a.dom);
  for (const Loop& loop : loops) {
    MotionState st;
    st.m = &m;
    st.f = &f;
    st.a = &a;
    st.loop = &loop;
    st.quads = a.loop_quads(loop);
    std::vector<std::size_t> order = find_invariants(st);
    if (order.empty()) continue;  // 没有不变运算

    std::string reason;
    if (preheader_obstacle(f, a, loop, reason)) {
      add_remark(missed, "licm", RemarkKind::Missed, f, a.header_quad(loop),
                 "循环（入口 " + block_name(loop.header) + "）有不变运算，但" + reason);
      continue;
    }

    long long next_temp = first_free_temp(f);
    std::vector<bool> moved(f.code.size(), false);
    std::vector<Quad> pre;                  // 前置结点里的四元式
    std::vector<std::size_t> split_at;      // 新开临时量的那几条：原处改成 A := 新临时量
    std::vector<Quad> split_quad;
    std::vector<std::size_t> judged;        // 判断过的不变运算
    std::vector<Verdict> verdicts;          // 对应的判断结果
    for (std::size_t s : order) {
      Operand temp = Operand::temp(next_temp);
      Verdict v = judge(st, s, moved, operand_name(m, temp));
      if (v.action == MOVE_HOIST) {
        moved[s] = true;
        pre.push_back(f.code[s]);
      } else if (v.action == MOVE_SPLIT) {
        Quad compute = f.code[s];  // 前置结点里：新临时量 := B op C
        compute.res = temp;
        pre.push_back(compute);
        Quad copy;                 // 原处：A := 新临时量
        copy.op = QOp::Assign;
        copy.a1 = temp;
        copy.res = f.code[s].res;
        copy.prov = f.code[s].prov;
        split_at.push_back(s);
        split_quad.push_back(copy);
        next_temp++;
      }
      judged.push_back(s);
      verdicts.push_back(v);
    }

    if (pre.empty()) {  // 一条都提不了，记下原因，看下一个循环
      for (std::size_t k = 0; k < judged.size(); k++) {
        add_remark(missed, "licm", RemarkKind::Missed, f, judged[k], verdicts[k].message);
      }
      continue;
    }
    for (std::size_t k = 0; k < judged.size(); k++) {
      if (verdicts[k].action != MOVE_KEEP) {
        add_remark(applied, "licm", RemarkKind::Applied, f, judged[k], verdicts[k].message);
      }
    }
    std::vector<bool> in_loop(f.code.size(), false);
    for (std::size_t i = 0; i < f.code.size(); i++) in_loop[i] = a.in_loop(loop, i);
    for (std::size_t k = 0; k < split_at.size(); k++) f.code[split_at[k]] = split_quad[k];
    std::vector<std::vector<Quad>> no_insert;  // 外提不在循环里插入四元式
    rewrite_loop(f, a.header_quad(loop), pre, in_loop, moved, no_insert);
    return true;
  }
  return false;
}

bool run_licm(Module& m, std::vector<Remark>& remarks) {
  bool changed = false;
  for (Function& f : m.functions) {
    if (f.code.empty() || has_extended_quads(f)) continue;  // 扩展四元式保守跳过
    for (int k = 0; k < kMaxMotions; k++) {
      std::vector<Remark> missed;
      if (!motion_once(m, f, remarks, missed)) {
        // 再也提不了了，这时的“没优化”原因才是最终的，记下来
        for (const Remark& r : missed) remarks.push_back(r);
        break;
      }
      changed = true;
    }
  }
  return changed;
}

std::string dump_loop_analysis(const Module& m, std::size_t index) {
  const Function& f = m.functions.at(index);
  FlowGraph g = build_flow_graph(f);
  Dominators dom = dominators(g);
  return dump_flow_graph(g) + "必经结点：\n" + dump_dominators(dom) + "循环：\n" +
         dump_loops(natural_loops(g, dom));
}

}  // namespace pl0::opt
