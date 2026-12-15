// 循环优化共用的分析结果与改写工具。负责人 C。
#include "loop_rewrite.hpp"

#include <algorithm>
#include <utility>

namespace pl0::opt {

LoopAnalysis::LoopAnalysis(const Module& m, const Function& f)
    : g(build_flow_graph(f)), dom(dominators(g)), rd(reaching_definitions(m, f, g)),
      lv(live_variables(m, f, g)) {
  ud.reserve(f.code.size());
  for (const Quad& q : f.code) ud.push_back(use_def(m, f, q));
}

bool LoopAnalysis::in_loop(const Loop& loop, std::size_t i) const {
  const std::size_t b = g.block_of[i];
  return b != kNoBlock && loop.contains[b];
}

std::vector<std::size_t> LoopAnalysis::loop_quads(const Loop& loop) const {
  std::vector<std::size_t> quads;
  for (std::size_t b : loop.blocks)
    for (std::size_t i = g.blocks[b].begin; i < g.blocks[b].end; ++i) quads.push_back(i);
  std::sort(quads.begin(), quads.end());
  return quads;
}

bool LoopAnalysis::live_after(const Loop& loop, Var v) const {
  for (std::size_t b : loop.blocks)
    for (std::size_t t : g.blocks[b].succ)
      if (!loop.contains[t] && lv.in[t].count(v)) return true;
  return false;
}

std::optional<std::string> preheader_obstacle(const Function& f, const LoopAnalysis& a,
                                              const Loop& loop) {
  const std::size_t h = a.header_quad(loop);
  if (h == 0) return "循环入口是过程的第一条四元式，前面放不下前置结点";
  for (std::size_t i : a.loop_quads(loop))
    if (f.code[i].op == QOp::Ret) return "循环中有 ret，暂不处理";
  const QOp prev = f.code[h - 1].op;
  if (a.in_loop(loop, h - 1) && prev != QOp::Jmp && prev != QOp::Ret)
    return "入口前一条在循环中且顺序流入入口，前置结点会被每轮循环执行，暂不处理";
  return std::nullopt;
}

void rewrite_loop(Function& f, std::size_t h, const std::vector<Quad>& pre,
                  const std::vector<bool>& in_loop, const std::vector<bool>& removed,
                  const std::vector<std::vector<Quad>>& after) {
  const std::size_t n = f.code.size();
  std::vector<std::optional<std::size_t>> target(n);
  for (std::size_t i = 0; i < n; ++i) target[i] = jump_target(f, f.code[i]);
  auto extra = [&](std::size_t i) -> const std::vector<Quad>* {
    return after.empty() || after[i].empty() ? nullptr : &after[i];
  };

  std::vector<Quad> code;
  code.reserve(n + pre.size());
  std::vector<std::size_t> start(n + 1, 0);  // 第 i 条（或代替它的 after[i]）的新位置，不含前置结点
  std::vector<std::size_t> own(n, 0);        // 第 i 条本身的新位置
  std::size_t preheader = 0;
  for (std::size_t i = 0; i < n; ++i) {
    if (i == h) {
      preheader = code.size();
      code.insert(code.end(), pre.begin(), pre.end());
    }
    start[i] = code.size();
    if (!removed[i]) {
      own[i] = code.size();
      code.push_back(f.code[i]);
    }
    if (const auto* more = extra(i)) code.insert(code.end(), more->begin(), more->end());
  }
  start[n] = code.size();
  // 被删且没有插入任何四元式的位置，顺延到下一条留下来的（不经过前置结点）
  for (std::size_t i = n; i-- > 0;)
    if (removed[i] && !extra(i)) start[i] = start[i + 1];

  for (std::size_t i = 0; i < n; ++i) {
    if (removed[i] || !target[i]) continue;
    const std::size_t to = *target[i];
    const std::size_t where = to == h && !in_loop[i] ? preheader : start[to];
    code[own[i]].res = Operand::quad_index(static_cast<std::uint32_t>(where));
  }
  f.code = std::move(code);
}

std::int64_t first_free_temp(const Function& f) {
  std::int64_t next = 0;
  for (const Quad& q : f.code)
    for (const Operand* x : {&q.a1, &q.a2, &q.res})
      if (x->kind == Operand::Kind::Temp) next = std::max(next, x->value + 1);
  return next;
}

std::string block_name(std::size_t b) { return "B" + std::to_string(b); }

}  // namespace pl0::opt
