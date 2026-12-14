// 基本块的 DAG 表示（课件第 10 章 10.2.2）。负责人 C。
//   叶结点：变量初值（记作 x0）或常数；read 读入的值也是叶结点。
//   内部结点：运算符，代表运算结果。
//   附加标识符：当前持有该结点值的变量 / 临时量。某个标识符被重新赋值时，
//   它从旧结点上摘下、挂到新结点上（课件 DAG 算法第 4 步）。
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "pl0/quad.hpp"
#include "quad_util.hpp"

namespace pl0::opt {

struct DagNode {
  enum class Kind : std::uint8_t { Const, Leaf, Input, Op };
  Kind kind = Kind::Leaf;
  QOp op = QOp::Nop;          ///< Op：运算符
  int left = -1, right = -1;  ///< Op：子结点；单目运算 right 为 -1
  std::int32_t value = 0;     ///< Const：常数值
  Operand leaf{};             ///< Leaf：取初值的操作数；Input：read 写入的变量
  std::vector<Var> ids;       ///< 附加标识符，按附加先后
};

class Dag {
 public:
  explicit Dag(const Module& m) : m_(&m) {}

  /// 操作数当前对应的结点：常数找 / 建常数结点；变量找它当前挂的结点，没有就建初值叶结点。
  int node_of(const Operand& x);
  int constant(std::int32_t v);
  std::optional<std::int32_t> constant_value(int n) const;
  /// 运算符相同、子结点相同的内部结点（公共子表达式）；加法、乘法按交换律比较。
  std::optional<int> find(QOp op, int left, int right) const;
  int make(QOp op, int left, int right);
  /// read x：x 得到一个未知的新值。
  int input(const Operand& x);
  /// x := 结点 n。返回 true 表示 x 本来就挂在 n 上（这条赋值多余）。
  bool attach(const Operand& x, int n);
  /// call 之后：所有变量标识符从结点上摘下（临时量属于本活动记录，不受影响）。
  /// 返回被摘下的变量和它们原来挂的结点。
  std::vector<std::pair<Var, int>> forget_variables();
  /// 结点当前的持有者：优先变量，其次最早附加的临时量；没有持有者返回空。
  std::optional<Var> holder(int n) const;

  const std::vector<DagNode>& nodes() const noexcept { return nodes_; }
  /// 每个结点一行，形如 "n5 = * n2 n4  {A, t5}"。
  std::string dump() const;

 private:
  int add(DagNode node);
  void detach(Var v);

  const Module* m_;
  std::vector<DagNode> nodes_;
  std::map<Var, int> current_;
  std::map<std::int32_t, int> constants_;
  std::map<std::tuple<QOp, int, int>, int> ops_;
};

}  // namespace pl0::opt
