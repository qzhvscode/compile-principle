#include "dag.hpp"

#include <algorithm>
#include <sstream>

namespace pl0::opt {

namespace {
std::tuple<QOp, int, int> op_key(QOp op, int left, int right) {
  if ((op == QOp::Add || op == QOp::Mul) && right < left) std::swap(left, right);
  return {op, left, right};
}
}  // namespace

int Dag::add(DagNode node) {
  nodes_.push_back(std::move(node));
  return static_cast<int>(nodes_.size() - 1);
}

int Dag::constant(std::int32_t v) {
  if (auto it = constants_.find(v); it != constants_.end()) return it->second;
  DagNode node;
  node.kind = DagNode::Kind::Const;
  node.value = v;
  const int n = add(std::move(node));
  constants_.emplace(v, n);
  return n;
}

int Dag::node_of(const Operand& x) {
  if (auto c = constant_of(*m_, x)) return constant(*c);
  const auto v = as_var(*m_, x);
  if (v) {
    if (auto it = current_.find(*v); it != current_.end()) return it->second;
  }
  DagNode node;
  node.kind = DagNode::Kind::Leaf;
  node.leaf = x;
  if (v) node.ids.push_back(*v);
  const int n = add(std::move(node));
  if (v) current_[*v] = n;
  return n;
}

std::optional<std::int32_t> Dag::constant_value(int n) const {
  const DagNode& node = nodes_.at(static_cast<std::size_t>(n));
  if (node.kind != DagNode::Kind::Const) return std::nullopt;
  return node.value;
}

std::optional<int> Dag::find(QOp op, int left, int right) const {
  auto it = ops_.find(op_key(op, left, right));
  if (it == ops_.end()) return std::nullopt;
  return it->second;
}

int Dag::make(QOp op, int left, int right) {
  DagNode node;
  node.kind = DagNode::Kind::Op;
  node.op = op;
  node.left = left;
  node.right = right;
  const int n = add(std::move(node));
  ops_.emplace(op_key(op, left, right), n);
  return n;
}

int Dag::input(const Operand& x) {
  DagNode node;
  node.kind = DagNode::Kind::Input;
  node.leaf = x;
  const int n = add(std::move(node));
  attach(x, n);
  return n;
}

void Dag::detach(Var v) {
  auto it = current_.find(v);
  if (it == current_.end()) return;
  auto& ids = nodes_[static_cast<std::size_t>(it->second)].ids;
  ids.erase(std::remove(ids.begin(), ids.end(), v), ids.end());
  current_.erase(it);
}

bool Dag::attach(const Operand& x, int n) {
  const auto v = as_var(*m_, x);
  if (!v) return false;
  if (auto it = current_.find(*v); it != current_.end()) {
    if (it->second == n) return true;
    detach(*v);
  }
  current_[*v] = n;
  nodes_[static_cast<std::size_t>(n)].ids.push_back(*v);
  return false;
}

std::vector<std::pair<Var, int>> Dag::forget_variables() {
  std::vector<std::pair<Var, int>> forgotten;
  for (const auto& entry : current_)
    if (!entry.first.temp) forgotten.push_back(entry);
  for (const auto& entry : forgotten) detach(entry.first);
  return forgotten;
}

std::optional<Var> Dag::holder(int n) const {
  const auto& ids = nodes_.at(static_cast<std::size_t>(n)).ids;
  for (const Var& v : ids)
    if (!v.temp) return v;
  if (!ids.empty()) return ids.front();
  return std::nullopt;
}

std::string Dag::dump() const {
  std::ostringstream out;
  for (std::size_t i = 0; i < nodes_.size(); ++i) {
    const DagNode& node = nodes_[i];
    out << 'n' << i << " = ";
    switch (node.kind) {
      case DagNode::Kind::Const: out << node.value; break;
      case DagNode::Kind::Leaf: out << operand_name(*m_, node.leaf) << '0'; break;
      case DagNode::Kind::Input: out << "read " << operand_name(*m_, node.leaf); break;
      case DagNode::Kind::Op:
        out << qop_name(node.op) << " n" << node.left;
        if (node.right >= 0) out << " n" << node.right;
        break;
    }
    out << "  {";
    for (std::size_t k = 0; k < node.ids.size(); ++k)
      out << (k ? ", " : "") << var_name(*m_, node.ids[k]);
    out << "}\n";
  }
  return out.str();
}

}  // namespace pl0::opt
