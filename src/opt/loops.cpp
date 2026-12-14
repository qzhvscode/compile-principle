#include "loops.hpp"

#include <algorithm>
#include <map>
#include <sstream>

namespace pl0::opt {

Dominators dominators(const FlowGraph& g) {
  const std::size_t n = g.blocks.size();
  Dominators dom(n, std::vector<bool>(n, false));
  if (n == 0) return dom;
  const auto reachable = reachable_blocks(g);
  // 初值：首结点只有自己；其余可到达结点取全集（只含可到达结点）。
  dom[0][0] = true;
  for (std::size_t k = 1; k < n; ++k)
    if (reachable[k])
      for (std::size_t d = 0; d < n; ++d) dom[k][d] = reachable[d];
  for (bool changed = true; changed;) {
    changed = false;
    for (std::size_t k = 1; k < n; ++k) {
      if (!reachable[k]) continue;
      std::vector<bool> next(n, true);
      bool any_pred = false;
      for (std::size_t p : g.blocks[k].pred) {
        if (!reachable[p]) continue;  // 不可到达的前驱不影响必经关系
        any_pred = true;
        for (std::size_t d = 0; d < n; ++d) next[d] = next[d] && dom[p][d];
      }
      if (!any_pred) next.assign(n, false);
      next[k] = true;
      if (next != dom[k]) {
        dom[k] = std::move(next);
        changed = true;
      }
    }
  }
  return dom;
}

std::vector<BackEdge> back_edges(const FlowGraph& g, const Dominators& dom) {
  std::vector<BackEdge> edges;
  for (std::size_t n = 0; n < g.blocks.size(); ++n)
    for (std::size_t d : g.blocks[n].succ)
      if (dom[n][d]) edges.push_back({n, d});
  return edges;
}

std::vector<Loop> natural_loops(const FlowGraph& g, const Dominators& dom) {
  const std::size_t n = g.blocks.size();
  std::map<std::size_t, Loop> by_header;
  for (const BackEdge& e : back_edges(g, dom)) {
    Loop& loop = by_header[e.to];
    if (loop.contains.empty()) {
      loop.header = e.to;
      loop.contains.assign(n, false);
      loop.contains[e.to] = true;
    }
    loop.latches.push_back(e.from);
    // 从 n 沿前驱逆向寻找，遇到入口 d 停止：找到的就是不经过 d 能到达 n 的结点。
    std::vector<std::size_t> todo;
    if (!loop.contains[e.from]) {
      loop.contains[e.from] = true;
      todo.push_back(e.from);
    }
    while (!todo.empty()) {
      const std::size_t m = todo.back();
      todo.pop_back();
      for (std::size_t p : g.blocks[m].pred) {
        if (loop.contains[p] || !dom[p][p]) continue;  // dom[p][p] 为假即 p 不可到达
        loop.contains[p] = true;
        todo.push_back(p);
      }
    }
  }
  std::vector<Loop> loops;
  for (auto& [header, loop] : by_header) {
    for (std::size_t k = 0; k < n; ++k) {
      if (!loop.contains[k]) continue;
      loop.blocks.push_back(k);
      const auto& succ = g.blocks[k].succ;
      if (std::any_of(succ.begin(), succ.end(), [&](std::size_t s) { return !loop.contains[s]; }))
        loop.exits.push_back(k);
    }
    std::sort(loop.latches.begin(), loop.latches.end());
    loops.push_back(std::move(loop));
  }
  std::stable_sort(loops.begin(), loops.end(), [](const Loop& a, const Loop& b) {
    return a.blocks.size() < b.blocks.size();
  });
  return loops;
}

namespace {
std::string block_set(const std::vector<std::size_t>& blocks) {
  std::string out = "{";
  for (std::size_t b : blocks) {
    if (out.size() > 1) out += ", ";
    out += "B" + std::to_string(b);
  }
  return out + "}";
}
}  // namespace

std::string dump_dominators(const Dominators& dom) {
  std::ostringstream out;
  for (std::size_t k = 0; k < dom.size(); ++k) {
    std::vector<std::size_t> ds;
    for (std::size_t d = 0; d < dom[k].size(); ++d)
      if (dom[k][d]) ds.push_back(d);
    out << 'B' << k << ": " << block_set(ds) << '\n';
  }
  return out.str();
}

std::string dump_loops(const std::vector<Loop>& loops) {
  std::ostringstream out;
  for (const Loop& loop : loops) {
    out << "入口 B" << loop.header << "：" << block_set(loop.blocks) << "，回边";
    for (std::size_t i = 0; i < loop.latches.size(); ++i)
      out << (i ? "、" : " ") << 'B' << loop.latches[i] << "→B" << loop.header;
    out << "，出口 " << block_set(loop.exits) << '\n';
  }
  return out.str();
}

}  // namespace pl0::opt
