/*
 * 程序名：cleanup.cpp
 * 所属模块：代码优化（C 负责）
 * 功能：几个“清理”类的优化：条件是常数的跳转化简（branch）；删除不可达代码和无用赋值（dce）；
 *       把删掉的四元式真正去掉并重新对上跳转下标（compact）。
 * 对应课件：第 10 章 10.2.1 第（3）步（不可到达的语句）；删除无用赋值
 * 主要函数：run_branch               branch pass 的入口
 *           run_dce                  dce pass 的入口
 *           remove_unreachable       删除不可到达的四元式
 *           remove_dead_assignments  按活跃变量删除无用赋值
 *           compact                  删掉 nop 并重新计算跳转目标
 * 输入：四元式（Module）
 * 输出：原地改写后的四元式、优化备注
 * 作者：刘通良（C）    日期：2026-12-14
 */
#include <set>

#include "cfg.hpp"
#include "liveness.hpp"
#include "passes.hpp"

namespace pl0::opt {

// 条件写成 "x > 0" 的样子，写备注用
static std::string condition_text(const Module& m, const Quad& q) {
  if (q.op == QOp::Jz) return operand_name(m, q.a1) + " = 0";
  std::string rel = qop_name(q.op).substr(1);  // "j<" 去掉前面的 j
  return operand_name(m, q.a1) + " " + rel + " " + operand_name(m, q.a2);
}

// 课件 10.2.1 第（3）步：不在任何基本块里的语句不可到达；流图里从首结点走不到的块也删掉。
// 函数最后一条 ret 要留着（后端要求每个函数以 ret 结尾）。先改成 nop，最后统一压缩
static bool remove_unreachable(Function& f, std::vector<Remark>& remarks) {
  FlowGraph g = build_flow_graph(f);
  std::vector<bool> reachable = reachable_blocks(g);
  std::size_t n = f.code.size();
  std::vector<bool> dead(n, false);
  for (std::size_t i = 0; i < n; i++) {
    std::size_t b = g.block_of[i];
    bool unreachable = (b == kNoBlock || !reachable[b]);
    bool final_ret = (i + 1 == n && f.code[i].op == QOp::Ret);
    dead[i] = unreachable && !final_ret && f.code[i].op != QOp::Nop;
  }
  bool any = false;
  std::size_t i = 0;
  while (i < n) {
    if (!dead[i]) {
      i++;
      continue;
    }
    // 连续的一段不可到达语句只写一条备注
    std::size_t j = i;
    while (j < n && dead[j]) j++;
    std::string message;
    if (j - i == 1) {
      message = "第 " + std::to_string(i) + " 条四元式不可到达，删除";
    } else {
      message = "第 " + std::to_string(i) + "–" + std::to_string(j - 1) + " 条四元式不可到达，删除";
    }
    add_remark(remarks, "dce", RemarkKind::Applied, f, i, message);
    for (std::size_t k = i; k < j; k++) f.code[k] = nop_of(f.code[k]);
    any = true;
    i = j;
  }
  return any;
}

// 删除无用赋值：x := … 以后 x 不再活跃（课件里“定值时不活跃”“又定值无引用”两种都是这种情况）。
// 删掉一条可能让别的赋值也变成无用，所以重复做，直到没有可删的。
// 可能除零的 / 和 mod 结果没用也不删，否则运行时错误就没了
static bool remove_dead_assignments(const Module& m, Function& f, std::vector<Remark>& remarks) {
  bool any = false;
  std::set<std::size_t> reported;  // 同一条除法只报一次
  bool again = true;
  while (again) {
    again = false;
    FlowGraph g = build_flow_graph(f);
    Liveness lv = live_variables(m, f, g);
    for (std::size_t i = 0; i < f.code.size(); i++) {
      Quad& q = f.code[i];
      if (g.block_of[i] == kNoBlock) continue;
      if (q.op != QOp::Assign && !is_arith(q.op)) continue;
      Var v;
      if (!as_var(m, q.res, v)) continue;
      if (lv.after[i].count(v) > 0) continue;  // 后面还要用，不是无用赋值
      if (q.op == QOp::Div || q.op == QOp::Mod) {
        int divisor = 0;
        if (!constant_of(m, q.a2, divisor) || divisor == 0) {
          if (reported.count(i) == 0) {
            reported.insert(i);
            add_remark(remarks, "dce", RemarkKind::Missed, f, i,
                       var_name(m, v) + " 之后不再使用，但除数可能为 0，保留这条除法以免吞掉运行时错误");
          }
          continue;
        }
      }
      add_remark(remarks, "dce", RemarkKind::Applied, f, i,
                 "删除无用赋值：" + var_name(m, v) + " 之后不再被引用");
      q = nop_of(q);
      any = true;
      again = true;
    }
  }
  return any;
}

/*
 * 函数：compact
 * 功能：真正删掉已经换成 nop 的四元式，并把跳转目标改成新的下标
 * 输入：f 一个过程的四元式
 * 输出：有没有删掉四元式
 * 实现思想：先算出每条四元式删完以后排第几（where 数组）。被删的那条，
 *           跳到它的跳转改成跳到它后面第一条留下来的四元式。最后按 where 改写每条跳转
 */
bool compact(Function& f) {
  int n = (int)f.code.size();
  std::vector<bool> drop(n, false);
  for (int i = 0; i < n; i++) drop[i] = (f.code[i].op == QOp::Nop);
  // 末尾的 nop 后面没有可以改指的位置，留着（正常情况下函数以 ret 结尾，不会出现）
  for (int i = n - 1; i >= 0 && drop[i]; i--) drop[i] = false;

  // where[i]：第 i 条在压缩后是第几条；被删的那条，跳到它的改为跳到它后面第一条留下的
  std::vector<int> where(n + 1, 0);
  int kept = 0;
  for (int i = 0; i < n; i++) {
    if (!drop[i]) {
      where[i] = kept;
      kept++;
    }
  }
  if (kept == n) return false;
  where[n] = kept;
  for (int i = n - 1; i >= 0; i--) {
    if (drop[i]) where[i] = where[i + 1];
  }

  std::vector<Quad> code;
  for (int i = 0; i < n; i++) {
    if (drop[i]) continue;
    Quad q = f.code[i];
    if (is_jump(q.op) && q.res.kind == Operand::Kind::QuadIndex && q.res.value >= 0 &&
        q.res.value < n) {
      q.res.value = where[q.res.value];
    }
    code.push_back(q);
  }
  f.code = code;
  return true;
}

bool run_branch(Module& m, std::vector<Remark>& remarks) {
  bool changed = false;
  for (Function& f : m.functions) {
    if (has_extended_quads(f)) continue;  // 含扩展四元式（数组、指针、返回值）的过程保守跳过
    for (std::size_t i = 0; i < f.code.size(); i++) {
      Quad& q = f.code[i];
      if (is_conditional(q.op)) {
        // 两个操作数都是常数，才能知道条件成不成立
        int a = 0;
        int b = 0;
        if (!constant_of(m, q.a1, a)) continue;
        if (q.op != QOp::Jz && !constant_of(m, q.a2, b)) continue;
        if (holds(q.op, a, b)) {
          add_remark(remarks, "branch", RemarkKind::Applied, f, i,
                     "条件 " + condition_text(m, q) + " 恒成立，改为无条件跳转");
          q.op = QOp::Jmp;
          q.a1 = Operand::none();
          q.a2 = Operand::none();
        } else {
          add_remark(remarks, "branch", RemarkKind::Applied, f, i,
                     "条件 " + condition_text(m, q) + " 恒不成立，删除这条跳转");
          q = nop_of(q);
        }
        changed = true;
      } else if (q.op == QOp::Jmp) {
        std::size_t target = 0;
        if (jump_target(f, q, target) && target == i + 1) {
          add_remark(remarks, "branch", RemarkKind::Applied, f, i, "无条件跳转的目标就是下一条，删除");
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
    if (f.code.empty() || has_extended_quads(f)) continue;  // 扩展四元式保守跳过
    if (remove_unreachable(f, remarks)) changed = true;
    if (remove_dead_assignments(m, f, remarks)) changed = true;
    if (compact(f)) changed = true;
  }
  return changed;
}

}  // namespace pl0::opt
