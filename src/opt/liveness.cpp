/*
 * 程序名：liveness.cpp
 * 所属模块：代码优化（C 负责）
 * 功能：求每个基本块入口、出口，以及每条四元式之后有哪些变量是活跃的
 *       （后面还会被引用、中间没有被重新赋值）。
 * 对应课件：第 10 章 删除无用赋值（“定值时不活跃”）
 * 主要函数：use_def         一条四元式引用了哪些单元、给哪个单元定值
 *           live_variables  解数据流方程，求活跃变量
 * 输入：整个程序 m、一个过程 f、它的程序流图 g
 * 输出：Liveness（in、out、after 三组集合）
 * 作者：刘通良（C）    日期：2026-12-14
 */
#include "liveness.hpp"

namespace pl0::opt {

// 变量、形参、引用形参（扩展）都算变量
static bool is_variable(const Symbol& s) {
  return s.kind == SymKind::Var || s.kind == SymKind::Param || s.kind == SymKind::RefParam;
}

// 操作数是临时量或变量时，加进引用集合
static void add_use(const Module& m, const Operand& x, UseDef& r) {
  Var v;
  if (as_var(m, x, v)) r.use.insert(v);
}

// 操作数是临时量或变量时，记为定值
static void set_def(const Module& m, const Operand& x, UseDef& r) {
  Var v;
  if (as_var(m, x, v)) {
    r.has_def = true;
    r.def = v;
  }
}

/*
 * 函数：use_def
 * 功能：求一条四元式引用的单元（use）和定值的单元（def）
 * 输入：m 整个程序；f 所在的过程；q 这条四元式
 * 输出：UseDef
 * 实现思想：普通运算引用两个运算对象、给结果定值。特殊的是 call 和 ret：
 *           被调过程能读任何变量，所以 call 当成引用了全部变量；
 *           回到调用者以后外层变量还会被用，所以 ret 当成引用了不属于本过程的变量。
 *           扩展操作（数组、指针、返回值）按各自读写的操作数标注
 */
UseDef use_def(const Module& m, const Function& f, const Quad& q) {
  UseDef r;
  if (q.op == QOp::Call) {
    for (const Symbol& s : m.symbols) {
      if (is_variable(s)) r.use.insert(Var{false, s.id});
    }
    set_def(m, q.res, r);  // 带返回值的 call（扩展）给结果定值，PL/0 的 call 没有结果
  } else if (q.op == QOp::Ret) {
    for (const Symbol& s : m.symbols) {
      if (is_variable(s) && s.scope != f.proc) r.use.insert(Var{false, s.id});
    }
  } else if (q.op == QOp::Read) {
    set_def(m, q.res, r);
  } else if (q.op == QOp::Assign) {
    add_use(m, q.a1, r);
    set_def(m, q.res, r);
  } else if (q.op == QOp::Write || q.op == QOp::Param || q.op == QOp::RetVal) {
    add_use(m, q.a1, r);
  } else if (q.op == QOp::LoadIdx) {  // res := arr[idx]
    add_use(m, q.a2, r);
    set_def(m, q.res, r);
  } else if (q.op == QOp::StoreIdx) {  // arr[idx] := res
    add_use(m, q.a2, r);
    add_use(m, q.res, r);
  } else if (q.op == QOp::AddrOf) {  // res := sym 的地址
    set_def(m, q.res, r);
  } else if (q.op == QOp::LoadInd) {  // res := *ptr
    add_use(m, q.a1, r);
    set_def(m, q.res, r);
  } else if (q.op == QOp::StoreInd) {  // *ptr := v
    add_use(m, q.a1, r);
    add_use(m, q.a2, r);
  } else if (is_arith(q.op)) {
    add_use(m, q.a1, r);
    add_use(m, q.a2, r);
    set_def(m, q.res, r);
  } else if (is_conditional(q.op)) {
    add_use(m, q.a1, r);
    add_use(m, q.a2, r);
  }
  return r;
}

/*
 * 函数：live_variables
 * 功能：活跃变量分析
 * 输入：m 整个程序；f 一个过程；g 它的程序流图
 * 输出：每块入口、出口的活跃集合，以及每条四元式执行完以后的活跃集合
 * 实现思想：先求每块的 use（先引用后定值）和 def（先定值）。然后解方程
 *           out[B] = B 所有后继的 in 的并集，in[B] = use[B] ∪ (out[B] - def[B])，
 *           从全空开始反复算，直到一轮下来哪个集合都没变。
 *           最后在块里从出口往回推一遍，得到每条四元式之后的活跃集合
 */
Liveness live_variables(const Module& m, const Function& f, const FlowGraph& g) {
  int n = (int)g.blocks.size();
  std::vector<UseDef> ud;
  for (const Quad& q : f.code) ud.push_back(use_def(m, f, q));

  // use[B]：在 B 里先引用、后定值的单元；def[B]：在 B 里先定值、后引用的单元
  std::vector<VarSet> use(n);
  std::vector<VarSet> def(n);
  for (int k = 0; k < n; k++) {
    for (std::size_t i = g.blocks[k].begin; i < g.blocks[k].end; i++) {
      for (const Var& v : ud[i].use) {
        if (def[k].count(v) == 0) use[k].insert(v);
      }
      if (ud[i].has_def && use[k].count(ud[i].def) == 0) def[k].insert(ud[i].def);
    }
  }

  Liveness lv;
  lv.in.resize(n);
  lv.out.resize(n);
  bool changed = true;
  while (changed) {
    changed = false;
    for (int k = n - 1; k >= 0; k--) {  // 倒着算收敛得快一些
      VarSet out;
      for (std::size_t s : g.blocks[k].succ) {
        for (const Var& v : lv.in[s]) out.insert(v);
      }
      VarSet in = use[k];
      for (const Var& v : out) {
        if (def[k].count(v) == 0) in.insert(v);
      }
      if (in != lv.in[k] || out != lv.out[k]) {
        lv.in[k] = in;
        lv.out[k] = out;
        changed = true;
      }
    }
  }

  // 在块里从出口往回推，得到每条四元式执行完以后的活跃集合
  lv.after.resize(f.code.size());
  for (int k = 0; k < n; k++) {
    VarSet live = lv.out[k];
    for (int i = (int)g.blocks[k].end - 1; i >= (int)g.blocks[k].begin; i--) {
      lv.after[i] = live;
      if (ud[i].has_def) live.erase(ud[i].def);
      for (const Var& v : ud[i].use) live.insert(v);
    }
  }
  return lv;
}

std::string dump_set(const Module& m, const VarSet& s) {
  std::string out = "{";
  bool first = true;
  for (const Var& v : s) {
    if (!first) out += ", ";
    out += var_name(m, v);
    first = false;
  }
  return out + "}";
}

}  // namespace pl0::opt
