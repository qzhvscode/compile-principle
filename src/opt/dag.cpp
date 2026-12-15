/*
 * 程序名：dag.cpp
 * 所属模块：代码优化（C 负责）
 * 功能：DAG 各个操作的实现：找/建结点、找公共子表达式、把标识符挂到结点上。
 * 对应课件：第 10 章 10.2.2 基本块的 DAG 算法
 * 主要函数：node_of  操作数对应哪个结点（第 1 步）
 *           find     找运算符和子结点都相同的结点（第 3 步，公共子表达式）
 *           attach   把被赋值的标识符挂到结点上（第 4 步）
 * 输入：基本块里的操作数、运算符
 * 输出：结点编号
 * 作者：刘通良（C）    日期：2026-12-14
 */
#include "dag.hpp"

namespace pl0::opt {

int Dag::add(const DagNode& node) {
  nodes.push_back(node);
  return (int)nodes.size() - 1;
}

int Dag::constant(int v) {
  for (std::size_t i = 0; i < nodes.size(); i++) {
    if (nodes[i].kind == NODE_CONST && nodes[i].value == v) return (int)i;
  }
  DagNode node;
  node.kind = NODE_CONST;
  node.value = v;
  return add(node);
}

int Dag::node_of(const Operand& x) {
  int c = 0;
  if (constant_of(*mod, x, c)) return constant(c);
  Var v;
  bool is_var = as_var(*mod, x, v);
  if (is_var && current.count(v) > 0) return current[v];
  // 第一次用到，建一个代表初值的叶结点
  DagNode node;
  node.kind = NODE_LEAF;
  node.leaf = x;
  if (is_var) node.ids.push_back(v);
  int n = add(node);
  if (is_var) current[v] = n;
  return n;
}

bool Dag::is_constant(int n, int& value) const {
  if (nodes[n].kind != NODE_CONST) return false;
  value = nodes[n].value;
  return true;
}

/*
 * 函数：Dag::find
 * 功能：找公共子表达式（课件 DAG 算法第 3 步）
 * 输入：op 运算符；left、right 左右子结点（单目运算 right 为 -1）
 * 输出：找到的结点编号，没有返回 -1
 * 实现思想：照课件的说法，在结点表里从前往后找“标记为 op、左右子结点也相同”的结点。
 *           加法和乘法满足交换律，左右换过来也算相同
 */
int Dag::find(QOp op, int left, int right) const {
  bool can_swap = (op == QOp::Add || op == QOp::Mul);  // 加法和乘法满足交换律
  for (std::size_t i = 0; i < nodes.size(); i++) {
    const DagNode& node = nodes[i];
    if (node.kind != NODE_OP || node.op != op) continue;
    if (node.left == left && node.right == right) return (int)i;
    if (can_swap && node.left == right && node.right == left) return (int)i;
  }
  return -1;
}

int Dag::make(QOp op, int left, int right) {
  DagNode node;
  node.kind = NODE_OP;
  node.op = op;
  node.left = left;
  node.right = right;
  return add(node);
}

int Dag::input(const Operand& x) {
  DagNode node;
  node.kind = NODE_INPUT;
  node.leaf = x;
  int n = add(node);
  attach(x, n);
  return n;
}

void Dag::detach(const Var& v) {
  if (current.count(v) == 0) return;
  std::vector<Var>& ids = nodes[current[v]].ids;
  for (std::size_t k = 0; k < ids.size(); k++) {
    if (ids[k] == v) {
      ids.erase(ids.begin() + k);
      break;
    }
  }
  current.erase(v);
}

/*
 * 函数：Dag::attach
 * 功能：处理 x := 结点 n（课件 DAG 算法第 4 步）
 * 输入：x 被赋值的操作数；n 结点编号
 * 输出：x 本来就挂在 n 上时返回 true（说明这条赋值是多余的）
 * 实现思想：x 原来挂在别的结点上，就先从那个结点的标识符表里摘掉，再挂到 n 上
 */
bool Dag::attach(const Operand& x, int n) {
  Var v;
  if (!as_var(*mod, x, v)) return false;
  if (current.count(v) > 0) {
    if (current[v] == n) return true;  // 本来就挂在 n 上
    detach(v);
  }
  current[v] = n;
  nodes[n].ids.push_back(v);
  return false;
}

void Dag::forget_variables(std::vector<Var>& vars, std::vector<int>& old_nodes) {
  // 先记下来再摘，边遍历 map 边删除容易出错
  for (std::map<Var, int>::iterator it = current.begin(); it != current.end(); ++it) {
    if (!it->first.temp) {
      vars.push_back(it->first);
      old_nodes.push_back(it->second);
    }
  }
  for (std::size_t k = 0; k < vars.size(); k++) detach(vars[k]);
}

bool Dag::holder(int n, Var& v) const {
  const std::vector<Var>& ids = nodes[n].ids;
  for (std::size_t k = 0; k < ids.size(); k++) {
    if (!ids[k].temp) {
      v = ids[k];
      return true;
    }
  }
  if (ids.empty()) return false;
  v = ids[0];
  return true;
}

std::string Dag::dump() const {
  std::string out;
  for (std::size_t i = 0; i < nodes.size(); i++) {
    const DagNode& node = nodes[i];
    out += "n" + std::to_string(i) + " = ";
    if (node.kind == NODE_CONST) {
      out += std::to_string(node.value);
    } else if (node.kind == NODE_LEAF) {
      out += operand_name(*mod, node.leaf) + "0";
    } else if (node.kind == NODE_INPUT) {
      out += "read " + operand_name(*mod, node.leaf);
    } else {
      out += qop_name(node.op) + " n" + std::to_string(node.left);
      if (node.right >= 0) out += " n" + std::to_string(node.right);
    }
    out += "  {";
    for (std::size_t k = 0; k < node.ids.size(); k++) {
      if (k > 0) out += ", ";
      out += var_name(*mod, node.ids[k]);
    }
    out += "}\n";
  }
  return out;
}

}  // namespace pl0::opt
