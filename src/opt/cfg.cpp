#include "cfg.hpp"

#include <algorithm>
#include <set>
#include <sstream>
#include <stdexcept>

namespace pl0::opt {

std::optional<std::size_t> jump_target(const Function& f, const Quad& q) {
  if (!is_jump(q.op)) return std::nullopt;
  if (q.res.kind == Operand::Kind::QuadIndex) {
    if (q.res.value < 0 || static_cast<std::uint64_t>(q.res.value) >= f.code.size())
      return std::nullopt;
    return static_cast<std::size_t>(q.res.value);
  }
  if (q.res.kind == Operand::Kind::Label) {
    for (std::size_t i = 0; i < f.code.size(); ++i) {
      const Quad& mark = f.code[i];
      if (mark.op == QOp::Label && mark.res.kind == Operand::Kind::Label &&
          mark.res.value == q.res.value)
        return i;
    }
  }
  return std::nullopt;
}

namespace {
std::size_t target_or_throw(const Function& f, std::size_t i) {
  const auto target = jump_target(f, f.code[i]);
  if (!target)
    throw std::invalid_argument("优化：过程 s" + std::to_string(f.proc) + " 第 " +
                                std::to_string(i) + " 条四元式的跳转目标无效");
  return *target;
}
}  // namespace

// 课件 10.2.1 划分基本块的算法，第（1）步：确定入口语句。
std::vector<std::size_t> find_leaders(const Function& f) {
  std::set<std::size_t> leaders;
  if (f.code.empty()) return {};
  leaders.insert(0);  // ① 程序首句
  for (std::size_t i = 0; i < f.code.size(); ++i) {
    const QOp op = f.code[i].op;
    if (!is_jump(op)) continue;
    leaders.insert(target_or_throw(f, i));                                   // ② 跳转到达语句
    if (is_conditional(op) && i + 1 < f.code.size()) leaders.insert(i + 1);  // ③ 条件跳转的次句
  }
  return {leaders.begin(), leaders.end()};
}

// 第（2）步：从入口语句到下一个入口语句之前，或到一条跳转语句（含），或到停语句（含）。
// 第（3）步：没有被划进任何基本块的语句不可到达，block_of 记为 kNoBlock，由 dce 删除。
FlowGraph build_flow_graph(const Function& f) {
  FlowGraph g;
  g.block_of.assign(f.code.size(), kNoBlock);
  const auto leaders = find_leaders(f);
  for (std::size_t k = 0; k < leaders.size(); ++k) {
    const std::size_t limit = k + 1 < leaders.size() ? leaders[k + 1] : f.code.size();
    BasicBlock b;
    b.begin = leaders[k];
    b.end = b.begin;
    while (b.end < limit) {
      const QOp op = f.code[b.end].op;
      g.block_of[b.end] = g.blocks.size();
      ++b.end;
      if (is_jump(op) || op == QOp::Ret) break;
    }
    g.blocks.push_back(std::move(b));
  }
  // 连边：跳转连到目标所在块；除无条件跳转和 Ret 外，还顺序流到下一块。
  for (std::size_t k = 0; k < g.blocks.size(); ++k) {
    auto link = [&g, k](std::size_t to) {
      auto& succ = g.blocks[k].succ;
      if (std::find(succ.begin(), succ.end(), to) != succ.end()) return;
      succ.push_back(to);
      g.blocks[to].pred.push_back(k);
    };
    const std::size_t last = g.blocks[k].end - 1;
    const QOp op = f.code[last].op;
    if (is_jump(op)) link(g.block_of[target_or_throw(f, last)]);
    if (op == QOp::Jmp || op == QOp::Ret) continue;
    const std::size_t next = last + 1;
    if (next < f.code.size() && g.block_of[next] != kNoBlock) link(g.block_of[next]);
  }
  return g;
}

std::vector<bool> reachable_blocks(const FlowGraph& g) {
  std::vector<bool> seen(g.blocks.size(), false);
  if (g.blocks.empty()) return seen;
  std::vector<std::size_t> todo{0};
  seen[0] = true;
  while (!todo.empty()) {
    const std::size_t b = todo.back();
    todo.pop_back();
    for (std::size_t s : g.blocks[b].succ) {
      if (seen[s]) continue;
      seen[s] = true;
      todo.push_back(s);
    }
  }
  return seen;
}

std::string dump_flow_graph(const FlowGraph& g) {
  std::ostringstream out;
  for (std::size_t k = 0; k < g.blocks.size(); ++k) {
    const auto& b = g.blocks[k];
    out << 'B' << k << " [" << b.begin << ", " << b.end << ")";
    if (!b.succ.empty()) {
      out << " ->";
      for (std::size_t s : b.succ) out << " B" << s;
    }
    out << '\n';
  }
  return out.str();
}

}  // namespace pl0::opt
