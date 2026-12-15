/*
 * 程序名：ivopt.cpp
 * 所属模块：代码优化（C 负责）
 * 功能：强度削弱与删除归纳变量。循环里的 J := I * c（I 每轮加一个常数）改成每轮 J := J + c*C，
 *       乘法变成加法；削弱以后如果 I 只剩控制条件在用，就把控制条件改成用 J，再删掉 I 的递归赋值。
 * 对应课件：第 10 章 10.3.2 强度削弱、10.3.3 删除归纳变量；第十章总结 S25–S33，例 10.9、10.10
 * 主要函数：run_iv          iv pass 的入口
 *           reduce_once     找一个能削弱的循环，做一次改写
 *           make_plan       找归纳变量，定出一个循环的改写方案
 *           find_basics     第 1 步，找基本归纳变量
 *           find_families   第 2 步，找同族归纳变量
 *           eliminate       第 4 步，删除归纳变量（含 32 位不溢出的判断）
 *           tested_range    算基本归纳变量在控制条件上的取值范围
 * 输入：四元式（Module）
 * 输出：原地改写后的四元式、优化备注
 * 作者：刘通良（C）    日期：2026-12-14
 */
//
// 做法：对每个自然循环 L（内层先做）：
//   1. 找基本归纳变量 I（S30）：I 在 L 中的定值全是 I := I ± C（C 是常数）。B 把 i := i + 1
//      翻成 (+, i, 1, t)、(:=, t, -, i) 两条，两种写法都认。call、read 可能改写 I 时 I 就不是。
//   2. 找和 I 同族的归纳变量 J = c1 * I + c2（S30）：
//        J := I * c、c * I、K * c（c 是常数）——乘法，S29 的“强度削弱 1”；
//        J := K ± x、x + K、x - K（K 是已经削弱的同族归纳变量，x 是循环不变量）——S29 的“强度削弱 2”。
//   3. 强度削弱（S25–S29）：前置结点里按原式算一次 J 的初值；循环中 I 每次加 C，紧跟着 J := J + c1*C；
//      原来的乘法（加法）删掉。J 在循环里的引用都在它的定值之后、同一块里、中间 I 没变，离开循环后
//      也不活跃时，直接让 J 自己递推（课件的 T2 := T2 + 10）；否则新开临时量 s 递推，原处改成 J := s。
//   4. 删除归纳变量（S30–S32）：入口结点的控制条件 I rop X 改用同族的 J：c1 * I + c2 rop' c1 * X + c2
//      （c1 < 0 时比较方向反过来）。I 在循环里只剩自己的递归赋值、离开循环后也不活跃时，删掉这些赋值。
//   5. 削弱以后循环里再没人引用的 J（例 10.9 的 T2、T6：只被 T3、T7 引用，而它们也削弱了）
//      不生成递推赋值（S30“删除无用赋值”）。
//
// 32 位回绕下的安全规则：
//   - 强度削弱总是对的：回绕就是模 2^32 运算，递推出来的 J 和 c1 * I + c2 模 2^32 相等。
//   - 删除归纳变量要求比较的结果不变，而回绕会改变大小关系，所以只在能证明不溢出时做：X、c2 是常数，
//     I 的初值是常数、只有一处递归赋值而且不在内层循环里（每轮至多加一次 C，I 依次经过 k0、k0 + C、…，
//     越不过第一个使控制条件不成立的值），由此算出 I 在这条控制条件上的全部取值，
//     c1 * I + c2 在整个范围内以及 c1 * X + c2 都不超出 32 位才改。
//     例外：= 和 <> 并且 c1 是奇数时，c1 在模 2^32 下可逆，c1 * I + c2 = c1 * X + c2 当且仅当 I = X，
//     不用证明不溢出。
//   课件例 10.10 的 R := 100 + T1 里 T1 的值不知道，10 * I + T1 可能溢出，这里不做；
//   tests/unit/test_iv.cpp 里有照课件改写以后真的算错的输入。
#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "loop_rewrite.hpp"
#include "passes.hpp"

namespace pl0::opt {

const int kMaxRewrites = 64;                     // 一个过程最多改写这么多次，防止出错时死循环
const long long kMin32 = -2147483648LL;          // 32 位整数的最小值
const long long kMax32 = 2147483647LL;           // 32 位整数的最大值
const long long kCoefLimit = 2147483648LL;       // |c1| 超过 2^31 就不再精确跟踪
const long long kOffsetLimit = 1099511627776LL;  // |c2| 超过 2^40 就不再精确跟踪

// ---------- 用到的数据结构 ----------

// I := I ± C 的一处递归赋值
struct Increment {
  bool has_add = false;  // 是不是 B 的两条写法 (+, I, C, t)、(:=, t, -, I)
  std::size_t add = 0;   // 两条写法时，前面那条 (+, I, C, t) 的下标
  std::size_t def = 0;   // 给 I 赋值的那条的下标
  long long step = 0;    // 带符号的 C
};

// 一个基本归纳变量和它的全部递归赋值
struct BasicIv {
  Var var;
  std::vector<Increment> incs;
};

// 和第 basic 个基本归纳变量同族的 J = c1 * I + c2
struct FamilyIv {
  std::size_t def = 0;            // 给 J 定值的四元式
  Var var;                        // J
  std::size_t basic = 0;          // 属于哪个基本归纳变量
  bool from_basic = false;        // 运算对象直接就是 I（不是别的同族归纳变量）
  int coef_mod = 0;               // c1 模 2^32
  bool coef_known = false;        // c1 的精确值知不知道
  long long coef = 0;             // c1 的精确值
  bool offset_known = false;      // c2 的精确值知不知道（含值未知的不变量时不知道）
  long long offset = 0;           // c2 的精确值
  std::string offset_text = "0";  // c2 的写法，写备注用
  bool fresh = false;             // true 表示 J 不能自己递推，要新开临时量
  std::string fresh_reason;       // 不能自己递推的原因
  Var keeper;                     // 负责递推的单元：J 自己或者新临时量
  bool used = true;               // 改写以后循环里还有没有人引用 keeper
};

// 运算对象是哪个归纳变量（找同族归纳变量时用）
struct IvSource {
  std::size_t basic = 0;
  bool from_basic = false;
  int coef_mod = 0;
  bool coef_known = false;
  long long coef = 0;
  bool offset_known = false;
  long long offset = 0;
  std::string offset_text;
};

// 一个循环的改写方案
struct IvPlan {
  std::vector<Quad> pre;                // 放进前置结点的四元式
  std::vector<bool> removed;            // removed[i]：第 i 条要删
  std::vector<std::vector<Quad>> after;  // after[i]：插在第 i 条后面的递推赋值
  std::vector<std::size_t> replaced_at;  // 原地替换的四元式下标
  std::vector<Quad> replaced_quad;       // 替换成什么
  std::vector<Remark> remarks;           // 这次改写的备注
};

// 处理一个循环时要用到的东西
struct IvState {
  const Module* m = nullptr;
  const Function* f = nullptr;
  const LoopAnalysis* a = nullptr;
  const Loop* loop = nullptr;
  const std::vector<Loop>* all_loops = nullptr;
  std::vector<std::size_t> quads;          // 循环里的四元式下标
  std::vector<bool> in_loop;               // in_loop[i]：第 i 条在不在循环里
  std::vector<BasicIv> basics;             // 基本归纳变量
  std::set<std::size_t> increment_quads;   // 基本归纳变量的递归赋值所在的四元式
  std::vector<FamilyIv> families;          // 同族归纳变量
  // 删除归纳变量的结果：第 elim_at 条控制条件改写成 elim_quad，备注是 elim_remark
  std::vector<std::size_t> elim_at;
  std::vector<Quad> elim_quad;
  std::vector<Remark> elim_remark;
};

// ---------- 小工具 ----------

static bool fits32(long long v) { return v >= kMin32 && v <= kMax32; }

// |v| 不超过 limit
static bool in_limit(long long v, long long limit) { return v <= limit && v >= -limit; }

// |a * c| 不超过 limit。先用除法判断，避免乘法本身溢出
static bool mul_in_limit(long long a, long long c, long long limit) {
  if (c == 0) return true;
  long long abs_a = a < 0 ? -a : a;
  long long abs_c = c < 0 ? -c : c;
  return abs_a <= limit / abs_c;
}

// I rop X 和 X rop' I 等价时的 rop'
static QOp mirror(QOp op) {
  if (op == QOp::JLt) return QOp::JGt;
  if (op == QOp::JLe) return QOp::JGe;
  if (op == QOp::JGt) return QOp::JLt;
  if (op == QOp::JGe) return QOp::JLe;
  return op;  // = 和 <> 不用变
}

static std::string rel_text(QOp op) {
  if (op == QOp::JEq) return "=";
  if (op == QOp::JNe) return "<>";
  if (op == QOp::JLt) return "<";
  if (op == QOp::JLe) return "<=";
  if (op == QOp::JGt) return ">";
  if (op == QOp::JGe) return ">=";
  return "?";
}

static bool is_relational(QOp op) {
  return op == QOp::JEq || op == QOp::JNe || op == QOp::JLt || op == QOp::JLe ||
         op == QOp::JGt || op == QOp::JGe;
}

// 写成 "3 * i"、"i"、"-i"、"3 * i + t1" 的样子
static std::string affine_text(long long coef, const std::string& var, const std::string& offset) {
  std::string s;
  if (coef == 1) {
    s = var;
  } else if (coef == -1) {
    s = "-" + var;
  } else {
    s = std::to_string(coef) + " * " + var;
  }
  if (offset != "0") {
    if (offset[0] == '-') {
      s += " - " + offset.substr(1);
    } else {
      s += " + " + offset;
    }
  }
  return s;
}

// 写成 "11、12" 的样子
static std::string number_list(const std::vector<std::size_t>& xs) {
  std::string s;
  for (std::size_t k = 0; k < xs.size(); k++) {
    if (k > 0) s += "、";
    s += std::to_string(xs[k]);
  }
  return s;
}

static std::string join_reasons(const std::vector<std::string>& why) {
  std::string text;
  for (std::size_t k = 0; k < why.size(); k++) {
    if (k > 0) text += "；";
    text += why[k];
  }
  return text;
}

// 操作数 x 是不是变量 v
static bool is_var_operand(const IvState& s, const Operand& x, const Var& v) {
  Var w;
  return as_var(*s.m, x, w) && w == v;
}

// 定值点 d 在不在循环里（入口定值不在）
static bool site_in_loop(const IvState& s, std::size_t d) { return d != kEntryDef && s.in_loop[d]; }

// ---------- 1. 基本归纳变量 ----------

// q 是 (+, v, C, _)、(+, C, v, _) 或 (-, v, C, _) 时，返回 true，带符号的 C 放在 step 里
static bool step_of(const IvState& s, const Quad& q, const Var& v, long long& step) {
  if (q.op != QOp::Add && q.op != QOp::Sub) return false;
  int c = 0;
  bool found = false;
  if (is_var_operand(s, q.a1, v)) {
    found = constant_of(*s.m, q.a2, c);
  } else if (q.op == QOp::Add && is_var_operand(s, q.a2, v)) {
    found = constant_of(*s.m, q.a1, c);
  }
  if (!found || c == 0) return false;
  if (q.op == QOp::Sub) {
    step = -(long long)c;
  } else {
    step = c;
  }
  return true;
}

// 第 i 条是不是 v 的递归赋值 v := v ± C，是的话填好 inc
static bool increment_at(const IvState& s, std::size_t i, const Var& v, Increment& inc) {
  const Function& f = *s.f;
  const Quad& q = f.code[i];
  if (!is_var_operand(s, q.res, v)) return false;
  long long step = 0;
  // 一条写法：(+, v, C, v)
  if (step_of(s, q, v, step)) {
    inc.has_add = false;
    inc.add = 0;
    inc.def = i;
    inc.step = step;
    return true;
  }
  // 两条写法：(+, v, C, t) 紧接着 (:=, t, -, v)，而且在同一个块里
  if (q.op == QOp::Assign && i > 0 && s.in_loop[i - 1] &&
      s.a->g.block_of[i - 1] == s.a->g.block_of[i]) {
    const Quad& add = f.code[i - 1];
    Var t;
    if (as_var(*s.m, q.a1, t) && t.temp && is_var_operand(s, add.res, t) && step_of(s, add, v, step)) {
      inc.has_add = true;
      inc.add = i - 1;
      inc.def = i;
      inc.step = step;
      return true;
    }
  }
  return false;
}

/*
 * 函数：find_basics
 * 功能：找循环里的基本归纳变量（课件 S30）
 * 输入：s 当前循环的状态
 * 输出：填好 s.basics 和 s.increment_quads
 * 实现思想：循环里被定值过的单元都是候选。一个候选在循环里的每一处定值都是 I := I ± C，
 *           它就是基本归纳变量。call 也算定值，而它不是 I := I ± C，所以有 call 的循环找不到
 */
static void find_basics(IvState& s) {
  std::set<Var> candidates;
  for (std::size_t i : s.quads) {
    if (s.a->ud[i].has_def) candidates.insert(s.a->ud[i].def);
  }
  for (const Var& v : candidates) {
    BasicIv b;
    b.var = v;
    bool ok = true;
    for (std::size_t i : s.quads) {
      if (!may_define(*s.m, *s.f, i, v)) continue;
      Increment inc;
      if (!increment_at(s, i, v, inc)) {
        ok = false;  // 有一处定值不是 v := v ± C
        break;
      }
      b.incs.push_back(inc);
    }
    if (!ok || b.incs.empty()) continue;
    for (const Increment& inc : b.incs) {
      if (inc.has_add) s.increment_quads.insert(inc.add);
      s.increment_quads.insert(inc.def);
    }
    s.basics.push_back(b);
  }
}

// v 是第几个基本归纳变量
static bool basic_index(const IvState& s, const Var& v, std::size_t& index) {
  for (std::size_t b = 0; b < s.basics.size(); b++) {
    if (s.basics[b].var == v) {
      index = b;
      return true;
    }
  }
  return false;
}

// ---------- 2. 同族归纳变量 ----------

// x 在第 i 条处是不是循环不变量：常数，或者定值点都在循环外
static bool invariant(const IvState& s, std::size_t i, const Operand& x) {
  int c = 0;
  if (constant_of(*s.m, x, c)) return true;
  Var v;
  if (!as_var(*s.m, x, v)) return false;
  std::vector<std::size_t> defs = s.a->rd.defs_of(i, v);
  for (std::size_t d : defs) {
    if (site_in_loop(s, d)) return false;
  }
  return true;
}

// x 在第 i 条处的值编译时知不知道：常数，或者唯一的到达定值在循环外、而且是“变量 := 常数”
static bool known_value(const IvState& s, std::size_t i, const Operand& x, long long& value) {
  int c = 0;
  if (constant_of(*s.m, x, c)) {
    value = c;
    return true;
  }
  Var v;
  if (!as_var(*s.m, x, v)) return false;
  std::vector<std::size_t> defs = s.a->rd.defs_of(i, v);
  if (defs.size() != 1 || defs[0] == kEntryDef || s.in_loop[defs[0]]) return false;
  const Quad& d = s.f->code[defs[0]];
  if (d.op != QOp::Assign) return false;
  if (constant_of(*s.m, d.a1, c)) {
    value = c;
    return true;
  }
  return false;
}

// v 是不是已经削弱、并且自己递推的同族归纳变量（循环里处处等于 c1 * I + c2）
static bool self_kept_family(const IvState& s, const Var& v, std::size_t& index) {
  for (std::size_t k = 0; k < s.families.size(); k++) {
    if (s.families[k].var == v && !s.families[k].fresh) {
      index = k;
      return true;
    }
  }
  return false;
}

// 第 j 条定值的 J 能不能自己递推。不能时返回 true，原因放在 reason 里
static bool needs_fresh(const IvState& s, std::size_t j, const Var& J, const Var& I,
                        std::string& reason) {
  const Module& m = *s.m;
  const Function& f = *s.f;
  std::string name = var_name(m, J);
  // J 在循环里还有别的定值
  for (std::size_t i : s.quads) {
    if (i != j && may_define(m, f, i, J)) {
      if (f.code[i].op == QOp::Call) {
        reason = "第 " + std::to_string(i) + " 条 call 可能改写 " + name;
      } else {
        reason = name + " 在循环中第 " + std::to_string(i) + " 条还有定值";
      }
      return true;
    }
  }
  // J 离开循环后还要用
  if (s.a->live_after(*s.loop, J)) {
    reason = name + " 离开循环后仍活跃";
    return true;
  }
  // J 的引用都要在它的定值之后、同一块里，而且中间 I 没变
  std::size_t block = s.a->g.block_of[j];
  for (std::size_t u : s.quads) {
    if (s.a->ud[u].use.count(J) == 0) continue;
    if (s.a->g.block_of[u] != block || u < j) {
      reason = "第 " + std::to_string(u) + " 条引用的 " + name + " 不在它的定值之后的同一块里";
      return true;
    }
    for (std::size_t k = j + 1; k < u; k++) {
      if (may_define(m, f, k, I)) {
        reason = "第 " + std::to_string(u) + " 条引用 " + name + " 之前 " + var_name(m, I) + " 已经变了";
        return true;
      }
    }
  }
  return false;
}

// 运算对象 x 是不是（和 J 不同的）基本归纳变量或已削弱的同族归纳变量，是的话填好 src
static bool find_source(const IvState& s, const Operand& x, const Var& J, IvSource& src) {
  Var v;
  if (!as_var(*s.m, x, v) || v == J) return false;
  std::size_t index = 0;
  if (basic_index(s, v, index)) {  // 就是 I 本身：I = 1 * I + 0
    src.basic = index;
    src.from_basic = true;
    src.coef_mod = 1;
    src.coef_known = true;
    src.coef = 1;
    src.offset_known = true;
    src.offset = 0;
    src.offset_text = "0";
    return true;
  }
  if (self_kept_family(s, v, index)) {  // 已削弱的 K = c1 * I + c2
    const FamilyIv& K = s.families[index];
    src.basic = K.basic;
    src.from_basic = false;
    src.coef_mod = K.coef_mod;
    src.coef_known = K.coef_known;
    src.coef = K.coef;
    src.offset_known = K.offset_known;
    src.offset = K.offset;
    src.offset_text = K.offset_text;
    return true;
  }
  return false;
}

// 写 c2 的样子：lhs op x
static std::string join_offset(const std::string& lhs, const std::string& op, const std::string& xs) {
  if (lhs == "0") {
    if (op == "-") return "-" + xs;
    return xs;
  }
  return lhs + " " + op + " " + xs;
}

/*
 * 函数：find_families
 * 功能：找和基本归纳变量同族的归纳变量 J = c1 * I + c2（课件 S30）
 * 输入：s 当前循环的状态；next_temp 可以用的新临时量编号；notes 存放“没优化”备注
 * 输出：填好 s.families
 * 实现思想：按顺序看循环里的乘法和加减法。一个运算对象是 I（或已经削弱的同族 K），
 *           另一个是常数（乘法）或循环不变量（加减法），结果 J 就和 I 同族，
 *           系数 c1、c2 由 K 的系数推出来。再判断 J 能不能自己递推
 */
static void find_families(IvState& s, long long next_temp, std::vector<Remark>& notes) {
  const Module& m = *s.m;
  const Function& f = *s.f;
  for (std::size_t j : s.quads) {
    const Quad& q = f.code[j];
    if (q.op != QOp::Mul && q.op != QOp::Add && q.op != QOp::Sub) continue;
    Var J;
    if (!as_var(m, q.res, J)) continue;
    std::size_t dummy = 0;
    if (s.increment_quads.count(j) > 0 || basic_index(s, J, dummy) || self_kept_family(s, J, dummy)) {
      continue;
    }

    // 找哪个运算对象是归纳变量，另一个记为 other
    IvSource src;
    bool source_first = true;
    const Operand* other = &q.a2;
    bool found = find_source(s, q.a1, J, src);
    if (!found) {
      found = find_source(s, q.a2, J, src);
      other = &q.a1;
      source_first = false;
    }
    IvSource other_src;
    if (!found || find_source(s, *other, J, other_src)) continue;  // 两个都是归纳变量也不行
    Var I = s.basics[src.basic].var;

    FamilyIv fam;
    fam.def = j;
    fam.var = J;
    fam.basic = src.basic;
    fam.from_basic = src.from_basic;
    if (q.op == QOp::Mul) {
      // 乘法：J = K * c，c1 和 c2 都乘上 c
      int c = 0;
      if (!constant_of(m, *other, c)) {
        if (src.from_basic && invariant(s, j, *other)) {
          add_remark(notes, "iv", RemarkKind::Missed, f, j,
                     "强度削弱：" + quad_text(m, q) + " 中 " + var_name(m, I) + " 是基本归纳变量，但乘数 " +
                         operand_name(m, *other) + " 不是常数，递推的步长要先另算，暂不处理");
        }
        continue;
      }
      if (c == 0 || c == 1) continue;  // 合并已知量、代数化简已经处理过了
      fam.coef_mod = wrap32((long long)src.coef_mod * c);
      if (src.coef_known && in_limit(src.coef * c, kCoefLimit)) {
        fam.coef_known = true;
        fam.coef = src.coef * c;
      }
      if (src.offset_known && mul_in_limit(src.offset, c, kOffsetLimit)) {
        fam.offset_known = true;
        fam.offset = src.offset * c;
      }
      if (src.offset_text == "0") {
        fam.offset_text = "0";
      } else {
        fam.offset_text = "(" + src.offset_text + ") * " + std::to_string(c);
      }
    } else {
      // 加减法：只削弱“已削弱的同族归纳变量 ± 不变量”（S29 强度削弱 2）；I ± x 削弱后不省运算
      if (src.from_basic || !invariant(s, j, *other)) continue;
      long long x = 0;
      bool x_known = known_value(s, j, *other, x);
      std::string xs = operand_name(m, *other);
      if (q.op == QOp::Add || source_first) {
        // K + x、x + K、K - x：c1 不变，c2 加上或减去 x
        bool plus = (q.op == QOp::Add);
        fam.coef_mod = src.coef_mod;
        fam.coef_known = src.coef_known;
        fam.coef = src.coef;
        if (src.offset_known && x_known) {
          long long sum = plus ? src.offset + x : src.offset - x;
          if (in_limit(sum, kOffsetLimit)) {
            fam.offset_known = true;
            fam.offset = sum;
          }
        }
        fam.offset_text = join_offset(src.offset_text, plus ? "+" : "-", xs);
      } else {
        // x - K：c1、c2 都变号，c2 再加上 x
        fam.coef_mod = wrap32(-(long long)src.coef_mod);
        if (src.coef_known) {
          fam.coef_known = true;
          fam.coef = -src.coef;
        }
        if (src.offset_known && x_known) {
          long long diff = x - src.offset;
          if (in_limit(diff, kOffsetLimit)) {
            fam.offset_known = true;
            fam.offset = diff;
          }
        }
        if (src.offset_text == "0") {
          fam.offset_text = xs;
        } else {
          fam.offset_text = xs + " - (" + src.offset_text + ")";
        }
      }
    }

    std::string reason;
    fam.fresh = needs_fresh(s, j, J, I, reason);
    fam.fresh_reason = reason;
    if (fam.fresh && q.op != QOp::Mul) continue;  // 加法改成复写加递推，不省运算，不做
    if (fam.fresh) {
      fam.keeper = Var{true, next_temp};
      next_temp++;
    } else {
      fam.keeper = J;
    }
    s.families.push_back(fam);
  }
}

// ---------- 4. 删除归纳变量 ----------

// I 等于 v 时，控制条件的结果是不是“留在循环里”
static bool stays(long long v, QOp rel, long long x, bool stay_when_true) {
  bool h = holds(rel, (int)v, (int)x);
  return h == stay_when_true;
}

/*
 * 函数：tested_range
 * 功能：算基本归纳变量 I 在控制条件上会取到的最小值和最大值
 * 输入：k0 I 进入循环时的值；step 每轮加多少；rel、x 控制条件 I rel x；
 *       stay_when_true 条件成立时是留在循环里（true）还是离开（false）
 * 输出：算得出来返回 true，范围放在 range_lo、range_hi 里；
 *       循环在 I 回绕之前不会从这里离开时返回 false
 * 实现思想：I 依次取 k0、k0 + step、k0 + 2*step……，找第一个使循环离开的值 k0 + n*step，
 *           范围就是 k0 到它。对 <、<=、>、>=，“留在循环里”先成立后不成立，是单调的，
 *           用二分查找找 n；对 = 和 <> 直接算
 */
static bool tested_range(long long k0, long long step, QOp rel, long long x, bool stay_when_true,
                         long long& range_lo, long long& range_hi) {
  if (!stays(k0, rel, x, stay_when_true)) {  // 第一次就离开
    range_lo = k0;
    range_hi = k0;
    return true;
  }
  // I 不回绕的话最多还能加 last 次
  long long last = 0;
  if (step > 0) {
    last = (kMax32 - k0) / step;
  } else {
    last = (kMin32 - k0) / step;
  }
  bool has_n = false;
  long long n = 0;
  bool stays_unequal = ((rel == QOp::JNe) == stay_when_true);
  if (rel == QOp::JEq || rel == QOp::JNe) {
    if (!stays_unequal) {
      // 留在循环的条件是 I = X：下一轮 I ≠ X 就离开
      if (last >= 1) {
        has_n = true;
        n = 1;
      }
    } else if ((x - k0) % step == 0 && (x - k0) / step >= 1 && (x - k0) / step <= last) {
      // 留在循环的条件是 I ≠ X：正好走到 X 时离开
      has_n = true;
      n = (x - k0) / step;
    }
  } else if (last >= 1 && !stays(k0 + last * step, rel, x, stay_when_true)) {
    // 先满足后不满足，二分找第一次不满足的 n
    long long left = 1;
    long long right = last;
    while (left < right) {
      long long mid = left + (right - left) / 2;
      if (stays(k0 + mid * step, rel, x, stay_when_true)) {
        left = mid + 1;
      } else {
        right = mid;
      }
    }
    has_n = true;
    n = left;
  }
  if (!has_n) return false;
  long long end = k0 + n * step;
  range_lo = std::min(k0, end);
  range_hi = std::max(k0, end);
  return true;
}

// 第 d 条不在当前循环的内层循环里：每轮至多执行一次
static bool at_most_once_per_iteration(const IvState& s, std::size_t d) {
  std::size_t block = s.a->g.block_of[d];
  for (const Loop& inner : *s.all_loops) {
    if (inner.header != s.loop->header && s.loop->contains[inner.header] && inner.contains[block]) {
      return false;
    }
  }
  return true;
}

// I 进入循环时的值：循环外到达入口的定值只有一个，而且是 I := 常数
static bool initial_value(const IvState& s, const Var& I, long long& k0) {
  std::size_t h = s.a->header_quad(*s.loop);
  bool has_outside = false;
  std::size_t outside = 0;
  std::vector<std::size_t> defs = s.a->rd.defs_of(h, I);
  for (std::size_t d : defs) {
    if (site_in_loop(s, d)) continue;
    if (has_outside || d == kEntryDef) return false;
    has_outside = true;
    outside = d;
  }
  if (!has_outside || s.f->code[outside].op != QOp::Assign) return false;
  int c = 0;
  if (constant_of(*s.m, s.f->code[outside].a1, c)) {
    k0 = c;
    return true;
  }
  return false;
}

// 写一条“不删除归纳变量”的备注
static void refuse(const IvState& s, std::vector<Remark>& notes, std::size_t test,
                   const std::string& name, const std::string& cond, const std::string& why) {
  add_remark(notes, "iv", RemarkKind::Missed, *s.f, test,
             "不删除归纳变量 " + name + "（控制条件 " + cond + "）：" + why);
}

/*
 * 函数：eliminate
 * 功能：删除第 b 个基本归纳变量 I（课件 S30–S32）
 * 输入：s 当前循环的状态；b 基本归纳变量的序号；p 改写方案；notes 存放“没优化”备注
 * 输出：能删时在 p 里标出要删的递归赋值，并记下改写后的控制条件
 * 实现思想：1. 在入口结点找 I 和常数比较的控制条件 I rel X；
 *           2. 检查 I 离开循环后不活跃，循环里除了控制条件和自己的递归赋值没人用 I；
 *           3. 算出 I 在控制条件上的取值范围，挑一个同族的 J = c1 * I + c2，
 *              确认 c1 * I + c2 在整个范围内不超出 32 位（= 和 <> 且 c1 是奇数时不用确认），
 *              就把条件改成 J rel' c1 * X + c2，删掉 I 的递归赋值
 */
static void eliminate(IvState& s, std::size_t b, IvPlan& p, std::vector<Remark>& notes) {
  const Module& m = *s.m;
  const Function& f = *s.f;
  const LoopAnalysis& a = *s.a;
  const BasicIv& basic = s.basics[b];
  Var I = basic.var;
  std::string name = var_name(m, I);

  // 和 I 同族的归纳变量。改写后还有人用（本来就要递推）的排前面，优先用它们，少留一个递推赋值
  std::vector<std::size_t> family_ids;
  for (std::size_t k = 0; k < s.families.size(); k++) {
    if (s.families[k].basic == b && s.families[k].used) family_ids.push_back(k);
  }
  for (std::size_t k = 0; k < s.families.size(); k++) {
    if (s.families[k].basic == b && !s.families[k].used) family_ids.push_back(k);
  }
  if (family_ids.empty()) return;

  // 1. 入口结点里 I 和常数比较、一边留在循环一边离开循环的条件跳转
  const BasicBlock& head = a.g.blocks[s.loop->header];
  bool has_test = false;
  std::size_t test = 0;
  QOp rel = QOp::Nop;
  long long x = 0;
  for (std::size_t i = head.begin; i < head.end; i++) {
    const Quad& q = f.code[i];
    if (!is_relational(q.op)) continue;
    bool left = is_var_operand(s, q.a1, I);
    bool right = is_var_operand(s, q.a2, I);
    if (left == right) continue;  // 两边都不是 I，或者两边都是
    std::size_t target = 0;
    if (!jump_target(f, q, target) || i + 1 >= f.code.size()) continue;
    if (s.in_loop[target] == s.in_loop[i + 1]) continue;  // 两个方向都在循环里（或都在外面）
    const Operand& bound = left ? q.a2 : q.a1;
    long long value = 0;
    if (!known_value(s, i, bound, value)) {
      add_remark(notes, "iv", RemarkKind::Missed, f, i,
                 "不删除归纳变量 " + name + "：控制条件中的 " + operand_name(m, bound) +
                     " 不是常数，无法证明换成同族归纳变量后不溢出");
      return;
    }
    has_test = true;
    test = i;
    rel = left ? q.op : mirror(q.op);  // 统一写成 I rel X
    x = value;
    break;
  }
  if (!has_test) return;
  const Quad& tq = f.code[test];
  std::size_t tq_target = 0;
  jump_target(f, tq, tq_target);
  bool stay_when_true = s.in_loop[tq_target];
  std::string cond = name + " " + rel_text(rel) + " " + std::to_string(x);

  // 2. I 在循环里只剩自己的递归赋值，离开循环后也不活跃，才能删
  if (a.live_after(*s.loop, I)) {
    refuse(s, notes, test, name, cond, name + " 离开循环后仍活跃");
    return;
  }
  std::set<std::size_t> own;  // 属于 I 自己的四元式：递归赋值、由 I 算出同族变量的那条
  for (const Increment& inc : basic.incs) {
    own.insert(inc.def);
    if (inc.has_add) {
      Var t;
      as_var(m, f.code[inc.add].res, t);
      std::size_t uses = 0;
      for (const UseDef& ud : a.ud) uses += ud.use.count(t);
      if (uses == 1) own.insert(inc.add);  // 中间的临时量只在给 I 赋值时用了一次
    }
  }
  for (std::size_t k : family_ids) {
    if (s.families[k].from_basic) own.insert(s.families[k].def);
  }
  for (std::size_t u : s.quads) {
    if (a.ud[u].use.count(I) > 0 && u != test && own.count(u) == 0) {
      refuse(s, notes, test, name, cond, name + " 在循环中第 " + std::to_string(u) + " 条还有引用");
      return;
    }
  }

  // 3. I 在控制条件上的取值范围（= 和 <> 且乘数为奇数时用不到）
  bool has_range = false;
  long long range_lo = 0;
  long long range_hi = 0;
  std::string range_why;   // 算不出范围的原因
  std::string range_text;  // 范围的说明
  long long k0 = 0;
  if (basic.incs.size() != 1) {
    range_why = name + " 在循环中有 " + std::to_string(basic.incs.size()) + " 处递归赋值，算不出它的取值范围";
  } else if (!at_most_once_per_iteration(s, basic.incs[0].def)) {
    range_why = name + " 的递归赋值在内层循环中，每轮可能加好几次，算不出它的取值范围";
  } else if (a.g.block_of[basic.incs[0].def] == s.loop->header) {
    range_why = name + " 的递归赋值在控制条件之前，暂不处理";
  } else if (!initial_value(s, I, k0)) {
    range_why = name + " 进入循环时的值不是常数，算不出它的取值范围";
  } else {
    long long step = basic.incs[0].step;
    has_range = tested_range(k0, step, rel, x, stay_when_true, range_lo, range_hi);
    if (!has_range) {
      range_why = name + " 从 " + std::to_string(k0) + " 起每轮加 " + std::to_string(step) +
                  "，回绕之前不会从这条控制条件离开循环";
    } else {
      range_text = name + " 进入循环时为 " + std::to_string(k0) + "、每轮加 " + std::to_string(step) +
                   "，在这条控制条件上取值 " + std::to_string(range_lo) + "…" + std::to_string(range_hi);
    }
  }

  // 挑一个能用的同族归纳变量
  std::vector<std::string> overflow;  // 每个不能用的原因
  for (std::size_t k : family_ids) {
    FamilyIv& fam = s.families[k];
    long long shown_coef = fam.coef_known ? fam.coef : fam.coef_mod;
    std::string formula = var_name(m, fam.var) + " = " + affine_text(shown_coef, name, fam.offset_text);
    if (!fam.offset_known) {
      overflow.push_back(formula + " 中 " + fam.offset_text + " 的值未知");
      continue;
    }
    QOp new_rel = rel;
    int bound = 0;
    std::string why;
    std::string failure;
    if (!has_range) {
      failure = range_why;
    } else if (!fam.coef_known || fam.coef == 0) {
      failure = formula + " 的系数超出 32 位";
    } else {
      long long c1 = fam.coef;
      long long c2 = fam.offset;
      long long at_lo = c1 * range_lo + c2;
      long long at_hi = c1 * range_hi + c2;
      long long at_x = c1 * x + c2;
      if (!fits32(at_lo) || !fits32(at_hi) || !fits32(at_x)) {
        long long where = x;
        if (!fits32(at_lo)) {
          where = range_lo;
        } else if (!fits32(at_hi)) {
          where = range_hi;
        }
        failure = range_text + "，" + formula + " 在 " + name + " = " + std::to_string(where) + " 时超出 32 位";
      } else {
        if (c1 < 0) new_rel = mirror(rel);  // 乘了负数，比较方向反过来
        bound = (int)at_x;
        why = range_text + "，" + formula + " 在整个范围内和 " + name + " = " + std::to_string(x) +
              " 时都不超出 32 位，两个条件等价";
      }
    }
    if (!failure.empty()) {
      bool odd_equality = (rel == QOp::JEq || rel == QOp::JNe) && (fam.coef_mod & 1) != 0;
      if (!odd_equality) {
        overflow.push_back(failure);
        continue;
      }
      // = 和 <> 且乘数为奇数：c1 在模 2^32 下可逆，不用证明不溢出
      bound = wrap32((long long)fam.coef_mod * x + fam.offset);
      why = "乘数 " + std::to_string(fam.coef_mod) + " 是奇数，在 32 位回绕下可逆，" + var_name(m, fam.keeper) +
            " " + rel_text(rel) + " " + std::to_string(bound) + " 当且仅当 " + cond + "，不必证明不溢出";
    }

    // 可以删：控制条件改成 J rel' bound，删掉 I 的递归赋值
    fam.used = true;
    Quad rewritten;
    rewritten.op = new_rel;
    rewritten.a1 = to_operand(fam.keeper);
    rewritten.a2 = Operand::constant(bound);
    rewritten.res = tq.res;
    rewritten.prov = tq.prov;
    std::vector<std::size_t> deleted;
    for (const Increment& inc : basic.incs) {
      p.removed[inc.def] = true;
      deleted.push_back(inc.def);
      if (inc.has_add && own.count(inc.add) > 0) {
        p.removed[inc.add] = true;
        deleted.push_back(inc.add);
      }
    }
    std::sort(deleted.begin(), deleted.end());
    std::string text = "删除归纳变量：控制条件 " + cond + " 改用同族归纳变量 " + formula + "，写成 " +
                       var_name(m, fam.keeper) + " " + rel_text(new_rel) + " " + std::to_string(bound) + "（" +
                       why + "）。" + name + " 离开循环后不再活跃，循环中只剩自己的递归赋值，删除第 " +
                       number_list(deleted) + " 条（课件 S30–S32）";
    s.elim_at.push_back(test);
    s.elim_quad.push_back(rewritten);
    add_remark(s.elim_remark, "iv", RemarkKind::Applied, f, test, text);
    return;
  }
  refuse(s, notes, test, name, cond, "无法证明换成同族归纳变量后不溢出：" + join_reasons(overflow));
}

// ---------- 5. 削弱以后没人引用的不再递推 ----------

static void mark_unused_keepers(IvState& s) {
  std::set<std::size_t> family_defs;
  for (const FamilyIv& fam : s.families) family_defs.insert(fam.def);
  for (std::size_t k = 0; k < s.families.size(); k++) {
    FamilyIv& fam = s.families[k];
    if (fam.fresh) continue;
    fam.used = false;
    for (std::size_t u : s.quads) {
      // 除了同族变量的定值（它们也会被削弱掉），还有别的地方引用 J
      if (s.a->ud[u].use.count(fam.var) > 0 && family_defs.count(u) == 0) fam.used = true;
    }
  }
}

// ---------- 备注 ----------

// 写一条“强度削弱”的备注
static void reduction_remark(const IvState& s, const FamilyIv& fam, std::vector<Remark>& out) {
  const Module& m = *s.m;
  const Quad& q = s.f->code[fam.def];
  const BasicIv& basic = s.basics[fam.basic];
  std::string I = var_name(m, basic.var);
  std::string J = var_name(m, fam.var);
  std::string K = var_name(m, fam.keeper);
  long long shown_coef = fam.coef_known ? fam.coef : fam.coef_mod;
  std::string formula = J + " = " + affine_text(shown_coef, I, fam.offset_text);
  std::set<long long> steps;
  for (const Increment& inc : basic.incs) steps.insert(inc.step);

  std::string text;
  if (q.op == QOp::Mul) {
    text = "强度削弱：";
  } else {
    text = "强度削弱（加法）：";
  }
  text += quad_text(m, q) + " 中 " + J + " 与基本归纳变量 " + I + " 同族（" + formula + "）。";
  text += "前置结点里按原式算一次初值，";
  if (steps.size() == 1) {
    long long step = *steps.begin();
    text += "循环中 " + I + " 每次加 " + std::to_string(step) + "，" + K + " 跟着加 " +
            std::to_string(wrap32((long long)fam.coef_mod * step));
  } else {
    text += "循环中 " + I + " 每次加 C，" + K + " 跟着加 " + std::to_string(fam.coef_mod) + " * C";
  }
  if (q.op == QOp::Mul) {
    text += "，乘法改成加法";
  } else {
    text += "，加法提到循环外";
  }
  if (fam.fresh) {
    text += "。" + fam.fresh_reason + "，不能让 " + J + " 自己递推，新开临时量 " + K + " 递推，原处改成 " + J +
            " := " + K;
  }
  if (!fam.used) text += "。削弱后循环中不再有人引用 " + J + "，不生成递推赋值（删除无用赋值）";
  if (q.op == QOp::Mul) {
    text += "（课件 S25–S29，例 10.9）";
  } else {
    text += "（课件 S27、S29：对加法的强度削弱即代码外提）";
  }
  add_remark(out, "iv", RemarkKind::Applied, *s.f, fam.def, text);
}

/*
 * 函数：make_plan
 * 功能：对一个循环找归纳变量，定出改写方案
 * 输入：s 当前循环的状态；next_temp 可以用的新临时量编号；notes 存放“没优化”备注
 * 输出：有可削弱的同族归纳变量时返回 true，方案放在 p 里
 * 实现思想：按 1、2、5、4、3 的顺序：先找基本和同族归纳变量，标出削弱后没人用的，
 *           再尝试删除归纳变量，最后为每个同族变量生成前置结点里的初值和循环里的递推赋值
 */
static bool make_plan(IvState& s, long long next_temp, std::vector<Remark>& notes, IvPlan& p) {
  const Function& f = *s.f;
  find_basics(s);
  if (s.basics.empty()) return false;
  find_families(s, next_temp, notes);
  if (s.families.empty()) return false;

  std::size_t n = f.code.size();
  p.removed.assign(n, false);
  p.after.assign(n, std::vector<Quad>());
  // 先标出改写后还有人引用、本来就要递推的，删除归纳变量时优先用它们
  mark_unused_keepers(s);
  for (std::size_t b = 0; b < s.basics.size(); b++) eliminate(s, b, p, notes);

  // 3. 强度削弱：前置结点里算初值，I 的每个递归赋值后面跟一条递推赋值
  for (const FamilyIv& fam : s.families) {
    const Quad& q = f.code[fam.def];
    Quad init = q;  // 前置结点里：keeper := 原来的式子
    init.res = to_operand(fam.keeper);
    p.pre.push_back(init);
    if (fam.fresh) {
      // 原处改成 J := 新临时量
      Quad copy;
      copy.op = QOp::Assign;
      copy.a1 = to_operand(fam.keeper);
      copy.res = to_operand(fam.var);
      copy.prov = q.prov;
      p.replaced_at.push_back(fam.def);
      p.replaced_quad.push_back(copy);
    } else {
      p.removed[fam.def] = true;  // J 自己递推，原来的乘法删掉
    }
    if (!fam.used) continue;
    for (const Increment& inc : s.basics[fam.basic].incs) {
      int delta = wrap32((long long)fam.coef_mod * inc.step);  // I 加 C 时 J 加 c1*C
      if (delta == 0) continue;
      Quad add;
      add.op = QOp::Add;
      add.a1 = to_operand(fam.keeper);
      add.a2 = Operand::constant(delta);
      add.res = to_operand(fam.keeper);
      add.prov = q.prov;
      p.after[inc.def].push_back(add);
    }
  }
  for (const FamilyIv& fam : s.families) reduction_remark(s, fam, p.remarks);
  for (std::size_t k = 0; k < s.elim_at.size(); k++) {
    p.replaced_at.push_back(s.elim_at[k]);
    p.replaced_quad.push_back(s.elim_quad[k]);
    p.remarks.push_back(s.elim_remark[k]);
  }
  return true;
}

/*
 * 函数：reduce_once
 * 功能：从内层循环开始，找一个能削弱的循环，做一次改写
 * 输入：m 整个程序；f 一个过程（会被改写）；out 存放这次改写的备注；
 *       missed 存放“没优化”备注（只在这次一处都没改成时才会用到）
 * 输出：做了改写返回 true
 * 实现思想：对每个循环调用 make_plan 定方案，再用 rewrite_loop 生成新的四元式。
 *           改完一个循环就返回，因为四元式变了，分析结果要重新算
 */
static bool reduce_once(const Module& m, Function& f, std::vector<Remark>& out,
                        std::vector<Remark>& missed) {
  LoopAnalysis a(m, f);
  std::vector<Loop> loops = natural_loops(a.g, a.dom);
  for (const Loop& loop : loops) {
    IvState s;
    s.m = &m;
    s.f = &f;
    s.a = &a;
    s.loop = &loop;
    s.all_loops = &loops;
    s.quads = a.loop_quads(loop);
    s.in_loop.assign(f.code.size(), false);
    for (std::size_t i : s.quads) s.in_loop[i] = true;

    std::vector<Remark> notes;
    IvPlan p;
    if (!make_plan(s, first_free_temp(f), notes, p)) {
      for (const Remark& r : notes) missed.push_back(r);
      continue;
    }
    std::string reason;
    if (preheader_obstacle(f, a, loop, reason)) {
      add_remark(missed, "iv", RemarkKind::Missed, f, a.header_quad(loop),
                 "循环（入口 " + block_name(loop.header) + "）有可削弱的归纳变量，但" + reason);
      continue;
    }
    for (const Remark& r : p.remarks) out.push_back(r);
    for (const Remark& r : notes) out.push_back(r);
    std::vector<bool> in_loop(f.code.size(), false);
    for (std::size_t i = 0; i < f.code.size(); i++) in_loop[i] = a.in_loop(loop, i);
    for (std::size_t k = 0; k < p.replaced_at.size(); k++) f.code[p.replaced_at[k]] = p.replaced_quad[k];
    rewrite_loop(f, a.header_quad(loop), p.pre, in_loop, p.removed, p.after);
    return true;
  }
  return false;
}

bool run_iv(Module& m, std::vector<Remark>& remarks) {
  bool changed = false;
  for (Function& f : m.functions) {
    if (f.code.empty() || has_extended_quads(f)) continue;  // 扩展四元式保守跳过
    for (int k = 0; k < kMaxRewrites; k++) {
      std::vector<Remark> missed;
      if (!reduce_once(m, f, remarks, missed)) {
        // 再也改不了了，这时的“没优化”原因才是最终的，记下来
        for (const Remark& r : missed) remarks.push_back(r);
        break;
      }
      changed = true;
    }
  }
  return changed;
}

}  // namespace pl0::opt
