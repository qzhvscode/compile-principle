/*
 * 程序名：loops.cpp
 * 所属模块：代码优化（C 负责）
 * 功能：在程序流图上找循环：先求必经结点，再找回边，由回边求出自然循环。
 *       代码外提、强度削弱都在这里找到的循环上做。
 * 对应课件：第 10 章 10.3 循环优化（必经结点、回边、自然循环）
 * 主要函数：dominators     迭代求每个结点的必经结点集
 *           back_edges     找回边
 *           natural_loops  求自然循环
 * 输入：程序流图 FlowGraph
 * 输出：必经结点表 Dominators、循环表 std::vector<Loop>
 * 作者：刘通良（C）    日期：2026-12-14
 */
#include "loops.hpp"

#include <algorithm>
#include <map>

namespace pl0::opt {

/*
 * 函数：dominators
 * 功能：求每个结点的必经结点集 D(n)
 * 输入：g 程序流图
 * 输出：dom[n][d] 为 true 表示 d 是 n 的必经结点
 * 实现思想：课件的迭代算法。D(首结点) = {首结点}，其他结点的初值是全部结点；
 *           然后反复用 D(n) = {n} ∪ (n 的所有前驱 p 的 D(p) 的交集) 去更新，直到不再变化。
 *           从首结点走不到的块不参加计算
 */
Dominators dominators(const FlowGraph& g) {
  std::size_t n = g.blocks.size();
  Dominators dom(n, std::vector<bool>(n, false));
  if (n == 0) return dom;
  std::vector<bool> reachable = reachable_blocks(g);

  // 初值：首结点只有自己；其他能走到的结点取全集（只算能走到的结点）
  dom[0][0] = true;
  for (std::size_t k = 1; k < n; k++) {
    if (!reachable[k]) continue;
    for (std::size_t d = 0; d < n; d++) dom[k][d] = reachable[d];
  }

  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t k = 1; k < n; k++) {
      if (!reachable[k]) continue;
      // 求所有前驱的 D 的交集
      std::vector<bool> next(n, true);
      bool any_pred = false;
      for (std::size_t p : g.blocks[k].pred) {
        if (!reachable[p]) continue;  // 走不到的前驱不影响必经关系
        any_pred = true;
        for (std::size_t d = 0; d < n; d++) next[d] = next[d] && dom[p][d];
      }
      if (!any_pred) next.assign(n, false);
      next[k] = true;  // 再并上 n 自己
      if (next != dom[k]) {
        dom[k] = next;
        changed = true;
      }
    }
  }
  return dom;
}

std::vector<BackEdge> back_edges(const FlowGraph& g, const Dominators& dom) {
  std::vector<BackEdge> edges;
  for (std::size_t n = 0; n < g.blocks.size(); n++) {
    for (std::size_t d : g.blocks[n].succ) {
      if (dom[n][d]) {  // d 是 n 的必经结点，n → d 就是回边
        BackEdge e;
        e.from = n;
        e.to = d;
        edges.push_back(e);
      }
    }
  }
  return edges;
}

// 按结点个数从少到多排序用
static bool fewer_blocks(const Loop& a, const Loop& b) { return a.blocks.size() < b.blocks.size(); }

/*
 * 函数：natural_loops
 * 功能：求程序流图里的全部自然循环
 * 输入：g 程序流图；dom 必经结点表
 * 输出：循环表，结点少的（内层循环）排在前面
 * 实现思想：回边 n → d 的自然循环 = {d} ∪ {不经过 d 就能到达 n 的结点}。
 *           做法是从 n 出发沿前驱往回找，碰到 d 就不再往前（d 一开始就放进循环里了）。
 *           同一个入口 d 的几条回边合成一个循环
 */
std::vector<Loop> natural_loops(const FlowGraph& g, const Dominators& dom) {
  std::size_t n = g.blocks.size();
  std::map<std::size_t, Loop> by_header;  // 入口结点 → 循环
  std::vector<BackEdge> edges = back_edges(g, dom);
  for (std::size_t e = 0; e < edges.size(); e++) {
    std::size_t from = edges[e].from;
    std::size_t to = edges[e].to;
    Loop& loop = by_header[to];
    if (loop.contains.empty()) {  // 这个入口第一次出现
      loop.header = to;
      loop.contains.assign(n, false);
      loop.contains[to] = true;
    }
    loop.latches.push_back(from);
    // 从 n 沿前驱往回找
    std::vector<std::size_t> stack;
    if (!loop.contains[from]) {
      loop.contains[from] = true;
      stack.push_back(from);
    }
    while (!stack.empty()) {
      std::size_t b = stack.back();
      stack.pop_back();
      for (std::size_t p : g.blocks[b].pred) {
        // dom[p][p] 为 false 说明 p 从首结点走不到，不算
        if (loop.contains[p] || !dom[p][p]) continue;
        loop.contains[p] = true;
        stack.push_back(p);
      }
    }
  }

  std::vector<Loop> loops;
  for (std::map<std::size_t, Loop>::iterator it = by_header.begin(); it != by_header.end(); ++it) {
    Loop& loop = it->second;
    for (std::size_t k = 0; k < n; k++) {
      if (!loop.contains[k]) continue;
      loop.blocks.push_back(k);
      // 有一个后继在循环外，k 就是出口结点
      bool is_exit = false;
      for (std::size_t s : g.blocks[k].succ) {
        if (!loop.contains[s]) is_exit = true;
      }
      if (is_exit) loop.exits.push_back(k);
    }
    std::sort(loop.latches.begin(), loop.latches.end());
    loops.push_back(loop);
  }
  // 内层循环结点少，排在前面先处理；结点一样多的保持原来的次序
  std::stable_sort(loops.begin(), loops.end(), fewer_blocks);
  return loops;
}

// 写成 "{B0, B1}" 的样子
static std::string block_set(const std::vector<std::size_t>& blocks) {
  std::string out = "{";
  for (std::size_t k = 0; k < blocks.size(); k++) {
    if (k > 0) out += ", ";
    out += "B" + std::to_string(blocks[k]);
  }
  return out + "}";
}

std::string dump_dominators(const Dominators& dom) {
  std::string out;
  for (std::size_t k = 0; k < dom.size(); k++) {
    std::vector<std::size_t> ds;
    for (std::size_t d = 0; d < dom[k].size(); d++) {
      if (dom[k][d]) ds.push_back(d);
    }
    out += "B" + std::to_string(k) + ": " + block_set(ds) + "\n";
  }
  return out;
}

std::string dump_loops(const std::vector<Loop>& loops) {
  std::string out;
  for (const Loop& loop : loops) {
    out += "入口 B" + std::to_string(loop.header) + "：" + block_set(loop.blocks) + "，回边";
    for (std::size_t i = 0; i < loop.latches.size(); i++) {
      out += (i > 0) ? "、" : " ";
      out += "B" + std::to_string(loop.latches[i]) + "→B" + std::to_string(loop.header);
    }
    out += "，出口 " + block_set(loop.exits) + "\n";
  }
  return out;
}

}  // namespace pl0::opt
