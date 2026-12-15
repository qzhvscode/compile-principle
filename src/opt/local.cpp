/*
 * 程序名：local.cpp
 * 所属模块：代码优化（C 负责）
 * 功能：基本块内的局部优化：合并已知量、删除公共子表达式，顺带做常量传播、复写传播、代数化简。
 * 对应课件：第 10 章 10.2.2 基本块的 DAG 表示及其应用
 * 主要函数：run_local        local pass 的入口
 *           optimize_blocks  对一个过程的每个基本块做局部优化
 *           arithmetic       处理一条运算四元式（合并已知量、代数化简、找公共子表达式）
 *           use_operand      处理一个运算对象（常量传播、复写传播）
 *           define           把被赋值的标识符挂到结点上
 * 输入：四元式（Module）
 * 输出：原地改写后的四元式、优化备注
 * 作者：刘通良（C）    日期：2026-12-14
 */
//
// 做法：每个基本块从前往后一条条处理，一边构造 DAG 一边改写四元式：
//   第 2 步 合并已知量：运算对象都是常数时，编译时就算出结果，改成 res := 常数；
//   第 3 步 找公共子表达式：已经有运算符相同、子结点也相同的结点时，改成 res := 保存它的单元；
//   第 4 步 把被赋值的标识符从旧结点摘下、挂到新结点上。前面的赋值是不是没用了，交给 dce 判断。
// 另外顺带做三件事：常量传播（操作数换成已知的常数）、复写传播（临时量换成值相同的变量）、
// 代数化简（x+0、x*1、x*0、x-x 等）。
//
// 只在原地改写，不调换四元式的次序，所以 call、read、write、param 和可能除零的除法的先后不变。
// call 之后被调过程可能改任何变量（嵌套在本过程里的过程还能改本过程的局部量），所以所有变量的
// 已知值、用到变量的公共子表达式都作废；临时量不受影响。
#include <map>

#include "cfg.hpp"
#include "passes.hpp"

namespace pl0::opt {

// 表达式原来的样子（运算符和两个操作数），只用来给“为什么没做”的备注找原因
struct Expr {
  QOp op;
  Operand a1;
  Operand a2;
};

struct SeenExpr {  // 表达式在第 at 条算过
  Expr e;
  std::size_t at;
};

struct KilledExpr {  // 表达式在第 at 条算过，被第 call_at 条 call 作废了
  Expr e;
  std::size_t at;
  std::size_t call_at;
};

struct LostValue {  // call 之前已知的常数值，以及 call 在第几条
  int value;
  std::size_t call_at;
};

// 处理一个基本块时要记住的东西
struct LocalState {
  LocalState(const Module& mod, Function& fn, std::vector<Remark>& out)
      : m(&mod), f(&fn), remarks(&out), dag(mod) {}

  const Module* m;
  Function* f;
  std::vector<Remark>* remarks;
  Dag dag;
  bool changed = false;
  // 下面三个只用来写“为什么没做”的备注
  std::vector<SeenExpr> seen;
  std::vector<KilledExpr> killed;
  std::map<Var, LostValue> lost;
};

static bool same_operand(const Operand& x, const Operand& y) {
  return x.kind == y.kind && x.value == y.value;
}

static bool same_expr(const Expr& e1, const Expr& e2) {
  return e1.op == e2.op && same_operand(e1.a1, e2.a1) && same_operand(e1.a2, e2.a2);
}

// 表达式里有没有用到 x
static bool mentions(const Expr& e, const Operand& x) {
  return same_operand(e.a1, x) || same_operand(e.a2, x);
}

// 表达式里有没有用到符号（变量或 const 常量）
static bool mentions_symbol(const Expr& e) {
  return e.a1.kind == Operand::Kind::Sym || e.a2.kind == Operand::Kind::Sym;
}

static std::string expr_text(const Module& m, const Quad& q) {
  if (is_binary(q.op)) {
    return operand_name(m, q.a1) + " " + qop_name(q.op) + " " + operand_name(m, q.a2);
  }
  return qop_name(q.op) + " " + operand_name(m, q.a1);
}

static void note(LocalState& s, RemarkKind kind, std::size_t i, const std::string& message) {
  add_remark(*s.remarks, "local", kind, *s.f, i, message);
}

static std::string name(LocalState& s, const Operand& x) { return operand_name(*s.m, x); }

// 代数化简的几种结果
enum Simplify { NO_SIMPLIFY, TO_CONSTANT, TO_LEFT, TO_RIGHT };

// l、r 是左右操作数的结点（单目运算 r 为 -1）。结果是常数时值存到 value 里
static Simplify simplify(const Dag& dag, QOp op, int l, int r, int& value) {
  int lv = 0;
  int rv = 0;
  bool lc = dag.is_constant(l, lv);
  bool rc = false;
  if (r >= 0) rc = dag.is_constant(r, rv);
  if (op == QOp::Add) {
    if (rc && rv == 0) return TO_LEFT;   // x + 0 = x
    if (lc && lv == 0) return TO_RIGHT;  // 0 + x = x
  } else if (op == QOp::Sub) {
    if (rc && rv == 0) return TO_LEFT;  // x - 0 = x
    if (l == r) {                       // x - x = 0
      value = 0;
      return TO_CONSTANT;
    }
  } else if (op == QOp::Mul) {
    if ((lc && lv == 0) || (rc && rv == 0)) {  // x * 0 = 0
      value = 0;
      return TO_CONSTANT;
    }
    if (rc && rv == 1) return TO_LEFT;   // x * 1 = x
    if (lc && lv == 1) return TO_RIGHT;  // 1 * x = x
  } else if (op == QOp::Div) {
    if (rc && rv == 1) return TO_LEFT;  // x / 1 = x
  } else if (op == QOp::Mod) {
    if (rc && (rv == 1 || rv == -1)) {  // x mod 1 = 0
      value = 0;
      return TO_CONSTANT;
    }
  }
  return NO_SIMPLIFY;
}

// 取操作数对应的结点，能换成常数或者更早的单元就顺便换掉
/*
 * 函数：use_operand
 * 功能：取运算对象 x 对应的 DAG 结点，能换的话顺便把 x 换掉
 * 输入：s 当前基本块的状态；i 四元式下标；x 运算对象（可能被改写）
 * 输出：x 对应的结点编号
 * 实现思想：结点是常数结点，就把 x 换成这个常数（常量传播）；
 *           x 是临时量，而这个结点上还挂着变量或更早的临时量，就换成它（复写传播），
 *           这样原来给临时量的赋值往往就没用了，交给 dce 删掉
 */
static int use_operand(LocalState& s, std::size_t i, Operand& x) {
  Var v;
  bool is_var = as_var(*s.m, x, v);
  int n = s.dag.node_of(x);
  if (!is_var) return n;  // 数字、const 常量本来就是常数

  if (s.lost.count(v) > 0) {
    LostValue lost = s.lost[v];
    note(s, RemarkKind::Missed, i,
         "第 " + std::to_string(lost.call_at) + " 条 call 可能改写 " + name(s, x) +
             "，不能沿用它之前的已知值 " + std::to_string(lost.value));
    s.lost.erase(v);
  }

  int c = 0;
  Var h;
  if (s.dag.is_constant(n, c)) {
    // 常量传播
    note(s, RemarkKind::Applied, i,
         "常量传播：" + name(s, x) + " 此处的值已知为 " + std::to_string(c));
    x = Operand::constant(c);
    s.changed = true;
  } else if (v.temp && s.dag.holder(n, h) && !(h == v)) {
    // 复写传播：临时量换成值相同的变量（或者更早的临时量），原来给临时量的赋值往往就没用了
    note(s, RemarkKind::Applied, i,
         "复写传播：" + name(s, x) + " 与 " + var_name(*s.m, h) + " 的值相同，改用 " +
             var_name(*s.m, h));
    x = to_operand(h);
    s.changed = true;
  }
  return n;
}

// x 被重新赋值了：以前用到 x 的表达式和现在的已经不是同一个值
static void forget_text(LocalState& s, const Operand& x) {
  Var v;
  if (!as_var(*s.m, x, v)) return;
  s.lost.erase(v);
  std::vector<SeenExpr> seen_left;
  for (std::size_t k = 0; k < s.seen.size(); k++) {
    if (!mentions(s.seen[k].e, x)) seen_left.push_back(s.seen[k]);
  }
  s.seen = seen_left;
  std::vector<KilledExpr> killed_left;
  for (std::size_t k = 0; k < s.killed.size(); k++) {
    if (!mentions(s.killed[k].e, x)) killed_left.push_back(s.killed[k]);
  }
  s.killed = killed_left;
}

// 记下表达式 e 在第 at 条算过（以前记过就更新位置）
static void remember_seen(LocalState& s, const Expr& e, std::size_t at) {
  for (std::size_t k = 0; k < s.seen.size(); k++) {
    if (same_expr(s.seen[k].e, e)) {
      s.seen[k].at = at;
      return;
    }
  }
  s.seen.push_back(SeenExpr{e, at});
}

// 记下表达式 e 被第 call_at 条 call 作废了
static void remember_killed(LocalState& s, const Expr& e, std::size_t at, std::size_t call_at) {
  for (std::size_t k = 0; k < s.killed.size(); k++) {
    if (same_expr(s.killed[k].e, e)) {
      s.killed[k].at = at;
      s.killed[k].call_at = call_at;
      return;
    }
  }
  s.killed.push_back(KilledExpr{e, at, call_at});
}

// 课件 DAG 算法第 4 步：把被赋值的标识符挂到结点 n 上
static void define(LocalState& s, std::size_t i, Quad& q, int n) {
  forget_text(s, q.res);
  if (s.dag.attach(q.res, n)) {
    note(s, RemarkKind::Applied, i, "删除冗余赋值：" + name(s, q.res) + " 已经是这个值");
    q = nop_of(q);
    s.changed = true;
  }
}

// 把四元式改成 res := from
static void to_copy(LocalState& s, Quad& q, const Operand& from) {
  q.op = QOp::Assign;
  q.a1 = from;
  q.a2 = Operand::none();
  s.changed = true;
}

/*
 * 函数：arithmetic
 * 功能：处理一条运算四元式 res := a1 op a2
 * 输入：s 当前基本块的状态；i 四元式下标；q 这条四元式（会被改写）
 * 输出：无，直接改 q
 * 实现思想：按课件 DAG 算法的顺序：
 *           第 2 步，两个运算对象都是常数就合并已知量，改成 res := 常数；
 *           然后看能不能代数化简，比如 x * 1 改成 res := x；
 *           第 3 步，DAG 里已经有相同的运算结点，就是公共子表达式，改成 res := 保存它的单元；
 *           都不行就新建一个运算结点。最后都要做第 4 步，把 res 挂到结果结点上
 */
static void arithmetic(LocalState& s, std::size_t i, Quad& q) {
  Expr text = {q.op, q.a1, q.a2};  // 操作数被换掉之前的样子
  int l = use_operand(s, i, q.a1);
  int r = -1;
  if (is_binary(q.op)) r = use_operand(s, i, q.a2);
  int lv = 0;
  int rv = 0;
  bool lc = s.dag.is_constant(l, lv);
  bool rc = true;  // 单目运算没有右操作数，当成已知的 0
  if (r >= 0) rc = s.dag.is_constant(r, rv);
  std::string shown = expr_text(*s.m, q);

  // 第 2 步：合并已知量
  if (lc && rc) {
    int v = 0;
    if (fold(q.op, lv, rv, v)) {
      note(s, RemarkKind::Applied, i, "合并已知量：" + shown + " = " + std::to_string(v));
      to_copy(s, q, Operand::constant(v));
      define(s, i, q, s.dag.constant(v));
      return;
    }
    note(s, RemarkKind::Missed, i, "除数为 0：" + shown + " 不在编译期计算，保留运行时错误");
  }

  // 代数化简
  int value = 0;
  Simplify how = simplify(s.dag, q.op, l, r, value);
  if (how == TO_CONSTANT) {
    note(s, RemarkKind::Applied, i, "代数化简：" + shown + " = " + std::to_string(value));
    to_copy(s, q, Operand::constant(value));
    define(s, i, q, s.dag.constant(value));
    return;
  }
  if (how == TO_LEFT || how == TO_RIGHT) {
    Operand from = q.a1;
    int from_node = l;
    if (how == TO_RIGHT) {
      from = q.a2;
      from_node = r;
    }
    note(s, RemarkKind::Applied, i, "代数化简：" + shown + " = " + name(s, from));
    to_copy(s, q, from);
    define(s, i, q, from_node);
    return;
  }

  // 第 3 步：找公共子表达式
  int found = s.dag.find(q.op, l, r);
  if (found >= 0) {
    Var h;
    if (s.dag.holder(found, h)) {
      note(s, RemarkKind::Applied, i,
           "删除公共子表达式：" + shown + " 前面已经算过，直接用 " + var_name(*s.m, h));
      to_copy(s, q, to_operand(h));
    } else {
      note(s, RemarkKind::Missed, i, shown + " 前面算过，但保存结果的单元都已被改写，只能重算");
    }
    define(s, i, q, found);
    return;
  }

  // 没找到。如果是被 call 作废的，写一条备注说明原因
  for (std::size_t k = 0; k < s.killed.size(); k++) {
    if (same_expr(s.killed[k].e, text)) {
      note(s, RemarkKind::Missed, i,
           shown + " 在第 " + std::to_string(s.killed[k].at) + " 条算过，但第 " +
               std::to_string(s.killed[k].call_at) + " 条 call 可能改写了其中的变量，不能复用");
      s.killed.erase(s.killed.begin() + k);
      break;
    }
  }
  define(s, i, q, s.dag.make(q.op, l, r));
  if (!mentions(text, q.res)) remember_seen(s, text, i);
}

static void call(LocalState& s, std::size_t i) {
  // 变量都从 DAG 上摘下来；摘之前值已知的，记下来写备注用
  std::vector<Var> vars;
  std::vector<int> old_nodes;
  s.dag.forget_variables(vars, old_nodes);
  for (std::size_t k = 0; k < vars.size(); k++) {
    int c = 0;
    if (s.dag.is_constant(old_nodes[k], c)) s.lost[vars[k]] = LostValue{c, i};
  }
  // 用到变量的表达式都作废
  std::vector<SeenExpr> seen_left;
  for (std::size_t k = 0; k < s.seen.size(); k++) {
    if (mentions_symbol(s.seen[k].e)) {
      remember_killed(s, s.seen[k].e, s.seen[k].at, i);
    } else {
      seen_left.push_back(s.seen[k]);
    }
  }
  s.seen = seen_left;
}

// 处理第 i 条四元式
static void run_quad(LocalState& s, std::size_t i) {
  Quad& q = s.f->code[i];
  if (q.op == QOp::Assign) {
    int n = use_operand(s, i, q.a1);
    define(s, i, q, n);
  } else if (q.op == QOp::Read) {
    forget_text(s, q.res);
    s.dag.input(q.res);
  } else if (q.op == QOp::Write || q.op == QOp::Param || q.op == QOp::RetVal) {
    use_operand(s, i, q.a1);
  } else if (q.op == QOp::Call) {
    call(s, i);
    if (q.res.kind != Operand::Kind::None) {  // 带返回值的 call（扩展）：结果的值不知道
      forget_text(s, q.res);
      s.dag.input(q.res);
    }
  } else if (q.op == QOp::LoadIdx) {  // 下面是扩展操作：结果的值都当成不知道
    use_operand(s, i, q.a2);
    forget_text(s, q.res);
    s.dag.input(q.res);
  } else if (q.op == QOp::StoreIdx) {
    use_operand(s, i, q.a2);
    use_operand(s, i, q.res);
  } else if (q.op == QOp::AddrOf) {
    forget_text(s, q.res);
    s.dag.input(q.res);
  } else if (q.op == QOp::LoadInd) {
    use_operand(s, i, q.a1);
    forget_text(s, q.res);
    s.dag.input(q.res);
  } else if (q.op == QOp::StoreInd) {  // 通过指针写可能改任何变量，和 call 一样处理
    use_operand(s, i, q.a1);
    use_operand(s, i, q.a2);
    call(s, i);
  } else if (is_arith(q.op)) {
    arithmetic(s, i, q);
  } else if (is_conditional(q.op)) {
    use_operand(s, i, q.a1);
    if (q.op != QOp::Jz) use_operand(s, i, q.a2);
  }
}

/*
 * 函数：optimize_blocks
 * 功能：对一个过程的每个基本块做局部优化
 * 输入：m 整个程序；f 一个过程（会被改写）；remarks 存放备注
 * 输出：每个基本块构造出来的 DAG（调试和写报告用）；changed 表示有没有改动
 * 实现思想：先划分基本块，然后每个块新建一个空的 DAG，从前往后逐条处理
 */
std::vector<Dag> optimize_blocks(const Module& m, Function& f, std::vector<Remark>& remarks,
                                 bool& changed) {
  std::vector<Dag> dags;
  if (f.code.empty()) return dags;
  FlowGraph g = build_flow_graph(f);
  for (std::size_t k = 0; k < g.blocks.size(); k++) {
    LocalState s(m, f, remarks);  // 每个基本块重新开始一个 DAG
    for (std::size_t i = g.blocks[k].begin; i < g.blocks[k].end; i++) run_quad(s, i);
    if (s.changed) changed = true;
    dags.push_back(s.dag);
  }
  return dags;
}

bool run_local(Module& m, std::vector<Remark>& remarks) {
  bool changed = false;
  for (Function& f : m.functions) {
    if (has_extended_quads(f)) continue;  // 含扩展四元式（数组、指针、返回值）的过程保守跳过
    optimize_blocks(m, f, remarks, changed);
    if (compact(f)) changed = true;
  }
  return changed;
}

std::string dump_dags(const Module& m, std::size_t index) {
  Module copy = m;
  Function& f = copy.functions.at(index);
  FlowGraph g = build_flow_graph(f);
  std::vector<Remark> ignored;
  bool changed = false;
  std::vector<Dag> dags = optimize_blocks(copy, f, ignored, changed);
  std::string out;
  for (std::size_t k = 0; k < dags.size(); k++) {
    out += "B" + std::to_string(k) + " [" + std::to_string(g.blocks[k].begin) + ", " +
           std::to_string(g.blocks[k].end) + ")\n";
    out += dags[k].dump();
  }
  return out;
}

}  // namespace pl0::opt
