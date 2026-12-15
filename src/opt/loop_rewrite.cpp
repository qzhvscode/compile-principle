/*
 * 程序名：loop_rewrite.cpp
 * 所属模块：代码优化（C 负责）
 * 功能：循环优化共用的分析和改写。分析：把流图、必经结点、到达定值、活跃变量一次算好；
 *       改写：在循环入口前插入前置结点，删除、插入四元式，然后把所有跳转目标重新对上。
 * 对应课件：第 10 章 10.3.1 代码外提（前置结点）
 * 主要函数：LoopAnalysis::LoopAnalysis  一次算好一个过程的各种分析结果
 *           preheader_obstacle         检查能不能放前置结点
 *           rewrite_loop               按改写方案生成新的四元式序列
 * 输入：一个过程的四元式、它的一个循环、改写方案（前置结点里的四元式、要删和要插入的四元式）
 * 输出：改写后的四元式
 * 作者：刘通良（C）    日期：2026-12-14
 */
#include "loop_rewrite.hpp"

#include <algorithm>

namespace pl0::opt {

LoopAnalysis::LoopAnalysis(const Module& m, const Function& f)
    : g(build_flow_graph(f)), dom(dominators(g)), rd(reaching_definitions(m, f, g)),
      lv(live_variables(m, f, g)) {
  for (const Quad& q : f.code) ud.push_back(use_def(m, f, q));
}

bool LoopAnalysis::in_loop(const Loop& loop, std::size_t i) const {
  std::size_t b = g.block_of[i];
  return b != kNoBlock && loop.contains[b];
}

std::vector<std::size_t> LoopAnalysis::loop_quads(const Loop& loop) const {
  std::vector<std::size_t> quads;
  for (std::size_t b : loop.blocks) {
    for (std::size_t i = g.blocks[b].begin; i < g.blocks[b].end; i++) quads.push_back(i);
  }
  std::sort(quads.begin(), quads.end());
  return quads;
}

std::size_t LoopAnalysis::header_quad(const Loop& loop) const { return g.blocks[loop.header].begin; }

bool LoopAnalysis::live_after(const Loop& loop, const Var& v) const {
  for (std::size_t b : loop.blocks) {
    for (std::size_t t : g.blocks[b].succ) {
      if (!loop.contains[t] && lv.in[t].count(v) > 0) return true;
    }
  }
  return false;
}

/*
 * 函数：preheader_obstacle
 * 功能：检查能不能在循环入口前面放前置结点
 * 输入：f 一个过程；a 它的分析结果；loop 要处理的循环
 * 输出：不能放时返回 true，原因放在 reason 里
 * 实现思想：前置结点放在入口语句前面，所以入口不能是第一条；循环里有 ret 的不处理；
 *           入口前一条如果在循环里、又会顺序走进入口，前置结点就会每轮都执行，也不行
 */
bool preheader_obstacle(const Function& f, const LoopAnalysis& a, const Loop& loop,
                        std::string& reason) {
  std::size_t h = a.header_quad(loop);
  if (h == 0) {
    reason = "循环入口是过程的第一条四元式，前面放不下前置结点";
    return true;
  }
  std::vector<std::size_t> quads = a.loop_quads(loop);
  for (std::size_t i : quads) {
    if (f.code[i].op == QOp::Ret) {
      reason = "循环中有 ret，暂不处理";
      return true;
    }
  }
  QOp prev = f.code[h - 1].op;
  if (a.in_loop(loop, h - 1) && prev != QOp::Jmp && prev != QOp::Ret) {
    reason = "入口前一条在循环中且顺序流入入口，前置结点会被每轮循环执行，暂不处理";
    return true;
  }
  return false;
}

/*
 * 函数：rewrite_loop
 * 功能：按改写方案重新生成一个过程的四元式
 * 输入：f 要改写的过程；h 循环入口第一条的下标；pre 放进前置结点的四元式；
 *       in_loop[i] 第 i 条在不在循环里；removed[i] 第 i 条要不要删；
 *       after[i] 要紧跟在第 i 条后面插入的四元式（after 可以为空，表示不插入）
 * 输出：无，直接改 f
 * 实现思想：先按原来的顺序把四元式抄到新序列里，到入口 h 之前先放 pre，
 *           同时记下每条原来的四元式在新序列里的位置。然后改跳转目标：
 *           循环外跳到 h 的改成跳前置结点，循环里跳到 h 的（回边）还跳 h；
 *           跳到被删掉的那条，改成跳到 after 里插在它位置上的第一条，没有就顺延到下一条。
 *           插入的四元式不能是跳转
 */
void rewrite_loop(Function& f, std::size_t h, const std::vector<Quad>& pre,
                  const std::vector<bool>& in_loop, const std::vector<bool>& removed,
                  const std::vector<std::vector<Quad>>& after) {
  std::size_t n = f.code.size();
  // 先记下每条跳转原来跳到第几条
  std::vector<bool> has_target(n, false);
  std::vector<std::size_t> target(n, 0);
  for (std::size_t i = 0; i < n; i++) {
    std::size_t t = 0;
    if (jump_target(f, f.code[i], t)) {
      has_target[i] = true;
      target[i] = t;
    }
  }

  std::vector<Quad> code;
  std::vector<std::size_t> start(n + 1, 0);  // 第 i 条（或者顶替它的 after[i]）在新序列里的位置
  std::vector<std::size_t> own(n, 0);        // 第 i 条自己在新序列里的位置
  std::vector<bool> has_after(n, false);     // 第 i 条后面有没有插入四元式
  std::size_t preheader = 0;                 // 前置结点在新序列里的位置
  for (std::size_t i = 0; i < n; i++) {
    if (i == h) {
      preheader = code.size();
      for (const Quad& q : pre) code.push_back(q);
    }
    start[i] = code.size();
    if (!removed[i]) {
      own[i] = code.size();
      code.push_back(f.code[i]);
    }
    if (!after.empty() && !after[i].empty()) {
      has_after[i] = true;
      for (const Quad& q : after[i]) code.push_back(q);
    }
  }
  start[n] = code.size();
  // 被删掉、又没插入东西的位置，顺延到下一条留下来的（不会顺延到前置结点里）
  for (int i = (int)n - 1; i >= 0; i--) {
    if (removed[i] && !has_after[i]) start[i] = start[i + 1];
  }

  // 改跳转目标
  for (std::size_t i = 0; i < n; i++) {
    if (removed[i] || !has_target[i]) continue;
    std::size_t to = target[i];
    std::size_t where = start[to];
    if (to == h && !in_loop[i]) where = preheader;  // 从循环外进来，先经过前置结点
    code[own[i]].res = Operand::quad_index((std::uint32_t)where);
  }
  f.code = code;
}

long long first_free_temp(const Function& f) {
  long long next = 0;
  for (const Quad& q : f.code) {
    if (q.a1.kind == Operand::Kind::Temp && q.a1.value + 1 > next) next = q.a1.value + 1;
    if (q.a2.kind == Operand::Kind::Temp && q.a2.value + 1 > next) next = q.a2.value + 1;
    if (q.res.kind == Operand::Kind::Temp && q.res.value + 1 > next) next = q.res.value + 1;
  }
  return next;
}

std::string block_name(std::size_t b) { return "B" + std::to_string(b); }

}  // namespace pl0::opt
