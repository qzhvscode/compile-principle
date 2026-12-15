/*
 * 程序名：dag.hpp
 * 所属模块：代码优化（C 负责）
 * 功能：基本块的 DAG（课件第 10 章 10.2.2），局部优化一边构造它一边改写四元式。
 * 主要内容：结构体 DagNode（一个结点）；类 Dag（结点表和“标识符挂在哪个结点上”）
 * 作者：刘通良（C）    日期：2026-12-14
 */
// DAG 里的结点：
//   叶结点：变量的初值（记作 x0）或常数；read 读进来的值也当成叶结点。
//   内部结点：运算符，代表运算结果。
//   附加标识符：当前持有这个结点值的变量或临时量。某个标识符被重新赋值时，
//   把它从旧结点上摘下来，挂到新结点上（课件 DAG 算法第 4 步）。
#pragma once

#include <map>
#include <string>
#include <vector>

#include "pl0/quad.hpp"
#include "quad_util.hpp"

namespace pl0::opt {

enum NodeKind { NODE_CONST, NODE_LEAF, NODE_INPUT, NODE_OP };

struct DagNode {
  NodeKind kind = NODE_LEAF;
  QOp op = QOp::Nop;    // NODE_OP：运算符
  int left = -1;        // NODE_OP：左子结点
  int right = -1;       // NODE_OP：右子结点，单目运算是 -1
  int value = 0;        // NODE_CONST：常数值
  Operand leaf;         // NODE_LEAF：取初值的操作数；NODE_INPUT：read 的变量
  std::vector<Var> ids; // 附加标识符，按挂上去的先后排
};

class Dag {
 public:
  Dag(const Module& m) : mod(&m) {}

  // 操作数现在对应哪个结点：常数找常数结点；变量找它现在挂的结点；都没有就新建一个叶结点
  int node_of(const Operand& x);
  // 值为 v 的常数结点，没有就新建
  int constant(int v);
  // 结点 n 是常数结点时，把值存到 value 里，返回 true
  bool is_constant(int n, int& value) const;
  // 课件第 3 步：找运算符相同、左右子结点也相同的结点，加法和乘法左右可以交换。没有返回 -1
  int find(QOp op, int left, int right) const;
  // 新建一个运算结点
  int make(QOp op, int left, int right);
  // read x：x 得到一个不知道的新值
  int input(const Operand& x);
  // x := 结点 n。如果 x 本来就挂在 n 上（这条赋值是多余的），返回 true
  bool attach(const Operand& x, int n);
  // call 以后：把所有变量从结点上摘下来（临时量在本过程的活动记录里，不受影响）。
  // 摘下来的变量和它原来挂的结点分别放到 vars、old_nodes 里
  void forget_variables(std::vector<Var>& vars, std::vector<int>& old_nodes);
  // 结点现在由谁保存着：优先选变量，其次选最早挂上去的临时量。没有人保存时返回 false
  bool holder(int n, Var& v) const;

  // 每个结点一行，像 "n5 = * n2 n4  {A, t5}"
  std::string dump() const;

  const Module* mod;
  std::vector<DagNode> nodes;
  std::map<Var, int> current;  // 每个标识符现在挂在哪个结点上

 private:
  int add(const DagNode& node);
  void detach(const Var& v);
};

}  // namespace pl0::opt
