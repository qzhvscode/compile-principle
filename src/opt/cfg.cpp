/*
 * 程序名：cfg.cpp
 * 所属模块：代码优化（C 负责）
 * 功能：按课件第 10 章 10.2.1 的算法把一个过程的四元式划分成基本块，再连成程序流图。
 *       后面的局部优化、活跃变量、循环查找都在流图上做。
 * 对应课件：第 10 章 10.2.1 基本块及流图
 * 主要函数：find_leaders      第（1）步，找入口语句
 *           build_flow_graph  第（2）（3）步，划分基本块并连边
 *           reachable_blocks  从首结点能走到哪些块（找不可到达的代码）
 * 输入：一个过程的四元式（Function）
 * 输出：程序流图 FlowGraph
 * 作者：刘通良（C）    日期：2026-12-14
 */
#include "cfg.hpp"

#include <set>
#include <stdexcept>

namespace pl0::opt {

bool jump_target(const Function& f, const Quad& q, std::size_t& target) {
  if (!is_jump(q.op)) return false;
  if (q.res.kind == Operand::Kind::QuadIndex) {
    // 直接给出了第几条
    if (q.res.value < 0 || q.res.value >= (long long)f.code.size()) return false;
    target = (std::size_t)q.res.value;
    return true;
  }
  if (q.res.kind == Operand::Kind::Label) {
    // 给的是标号，找同一个编号的 label 四元式
    for (std::size_t i = 0; i < f.code.size(); i++) {
      const Quad& mark = f.code[i];
      if (mark.op == QOp::Label && mark.res.kind == Operand::Kind::Label &&
          mark.res.value == q.res.value) {
        target = i;
        return true;
      }
    }
  }
  return false;
}

// 第 i 条跳转的目标，找不到说明 B 给的四元式有问题，直接报错
static std::size_t target_or_throw(const Function& f, std::size_t i) {
  std::size_t target = 0;
  if (!jump_target(f, f.code[i], target)) {
    throw std::invalid_argument("优化：过程 s" + std::to_string(f.proc) + " 第 " +
                                std::to_string(i) + " 条四元式的跳转目标无效");
  }
  return target;
}

/*
 * 函数：find_leaders
 * 功能：找出所有入口语句（课件 10.2.1 第（1）步）
 * 输入：f 一个过程的四元式
 * 输出：入口语句的下标，从小到大
 * 实现思想：按课件的三条规则：①过程的第一条；②跳转语句跳到的那一条；③条件跳转的下一条。
 *           用 set 保存，自动去掉重复并排好序
 */
std::vector<std::size_t> find_leaders(const Function& f) {
  std::vector<std::size_t> result;
  if (f.code.empty()) return result;
  std::set<std::size_t> leaders;  // 用 set 去掉重复的，顺便排好序
  leaders.insert(0);              // ① 第一句
  for (std::size_t i = 0; i < f.code.size(); i++) {
    QOp op = f.code[i].op;
    if (!is_jump(op)) continue;
    leaders.insert(target_or_throw(f, i));  // ② 跳转到达的语句
    if (is_conditional(op) && i + 1 < f.code.size()) {
      leaders.insert(i + 1);  // ③ 条件跳转的下一句
    }
  }
  for (std::size_t x : leaders) result.push_back(x);
  return result;
}

// 加一条 from -> to 的边，已经有了就不再加
static void add_edge(FlowGraph& g, std::size_t from, std::size_t to) {
  std::vector<std::size_t>& succ = g.blocks[from].succ;
  for (std::size_t s : succ) {
    if (s == to) return;
  }
  succ.push_back(to);
  g.blocks[to].pred.push_back(from);
}

/*
 * 函数：build_flow_graph
 * 功能：划分基本块并构造程序流图（课件 10.2.1 第（2）（3）步）
 * 输入：f 一个过程的四元式
 * 输出：FlowGraph：基本块列表、每块的前驱和后继、每条四元式在哪个块里
 * 实现思想：每个入口语句开始一个基本块，一直到下一个入口语句之前，或者遇到跳转、ret 为止。
 *           没被划进任何块的语句不可到达。连边时：块的最后一条是跳转就连到目标所在的块；
 *           不是无条件跳转、也不是 ret，就还会顺序走到下一块
 */
FlowGraph build_flow_graph(const Function& f) {
  FlowGraph g;
  std::size_t n = f.code.size();
  g.block_of.assign(n, kNoBlock);
  std::vector<std::size_t> leaders = find_leaders(f);

  // 第（2）步：从一个入口语句开始，到下一个入口语句之前、或者一条跳转语句、或者 ret 为止
  for (std::size_t k = 0; k < leaders.size(); k++) {
    std::size_t limit = n;
    if (k + 1 < leaders.size()) limit = leaders[k + 1];
    BasicBlock b;
    b.begin = leaders[k];
    b.end = b.begin;
    while (b.end < limit) {
      QOp op = f.code[b.end].op;
      g.block_of[b.end] = g.blocks.size();
      b.end++;
      if (is_jump(op) || op == QOp::Ret) break;
    }
    g.blocks.push_back(b);
  }
  // 第（3）步：没被划进任何块的语句，block_of 还是 kNoBlock，由 dce 删掉

  // 连边：跳转连到目标所在的块；除了无条件跳转和 ret，还会顺序走到下一块
  for (std::size_t k = 0; k < g.blocks.size(); k++) {
    std::size_t last = g.blocks[k].end - 1;
    QOp op = f.code[last].op;
    if (is_jump(op)) {
      add_edge(g, k, g.block_of[target_or_throw(f, last)]);
    }
    if (op == QOp::Jmp || op == QOp::Ret) continue;
    std::size_t next = last + 1;
    if (next < n && g.block_of[next] != kNoBlock) {
      add_edge(g, k, g.block_of[next]);
    }
  }
  return g;
}

/*
 * 函数：reachable_blocks
 * 功能：求从首结点出发能走到的块，走不到的块是不可到达的代码
 * 输入：g 程序流图
 * 输出：每块一个 bool，true 表示能走到
 * 实现思想：深度优先搜索，用一个栈保存还没处理的块
 */
std::vector<bool> reachable_blocks(const FlowGraph& g) {
  std::vector<bool> seen(g.blocks.size(), false);
  if (g.blocks.empty()) return seen;
  // 用一个栈做深度优先搜索
  std::vector<std::size_t> stack;
  stack.push_back(0);
  seen[0] = true;
  while (!stack.empty()) {
    std::size_t b = stack.back();
    stack.pop_back();
    for (std::size_t s : g.blocks[b].succ) {
      if (!seen[s]) {
        seen[s] = true;
        stack.push_back(s);
      }
    }
  }
  return seen;
}

std::string dump_flow_graph(const FlowGraph& g) {
  std::string out;
  for (std::size_t k = 0; k < g.blocks.size(); k++) {
    const BasicBlock& b = g.blocks[k];
    out += "B" + std::to_string(k) + " [" + std::to_string(b.begin) + ", " +
           std::to_string(b.end) + ")";
    if (!b.succ.empty()) {
      out += " ->";
      for (std::size_t s : b.succ) out += " B" + std::to_string(s);
    }
    out += "\n";
  }
  return out;
}

}  // namespace pl0::opt
