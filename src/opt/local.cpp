// 基本块内局部优化（课件第 10 章 10.2.2“基本块的 DAG 算法”）。负责人 C。
//
// 对每个基本块，按顺序处理每条四元式，一边构造 DAG 一边改写：
//   第 2 步 合并已知量：运算对象都是常数时在编译期算出结果，四元式改成 res := 常数；
//   第 3 步 找公共子表达式：已有运算符相同、子结点相同的结点时，改成 res := 持有者；
//   第 4 步 被赋值的标识符从旧结点摘下、挂到新结点；之前的赋值是否无用由 dce 按活跃变量判断。
// 另外顺带做三件事：常量传播（操作数换成已知常数）、复写传播（临时量换成同值的变量）、
// 代数化简（x+0、x*1、x*0、x-x 等）。
//
// 只就地改写四元式，不调换次序，所以 call、read、write、param 以及可能除零的 Div / Mod
// 的相对次序保持不变。call 之后被调过程可能改写任何变量（包括嵌套在本过程里的过程改写本过程的
// 局部量），所以所有变量的已知值、以它们为运算对象的公共子表达式都作废；临时量不受影响。
#include <map>
#include <sstream>
#include <tuple>

#include "cfg.hpp"
#include "passes.hpp"

namespace pl0::opt {

namespace {

constexpr std::string_view kPass = "local";

/// 按原样（运算符和两个操作数）记下的表达式，只用来给“没做”的备注找原因。
using Text = std::tuple<QOp, Operand::Kind, std::int64_t, Operand::Kind, std::int64_t>;

Text text_of(const Quad& q) { return {q.op, q.a1.kind, q.a1.value, q.a2.kind, q.a2.value}; }

bool mentions(const Text& t, const Operand& x) {
  return (std::get<1>(t) == x.kind && std::get<2>(t) == x.value) ||
         (std::get<3>(t) == x.kind && std::get<4>(t) == x.value);
}

bool mentions_symbol(const Text& t) {
  return std::get<1>(t) == Operand::Kind::Sym || std::get<3>(t) == Operand::Kind::Sym;
}

std::string expr_text(const Module& m, const Quad& q) {
  if (is_binary(q.op))
    return operand_name(m, q.a1) + " " + std::string(qop_name(q.op)) + " " +
           operand_name(m, q.a2);
  return std::string(qop_name(q.op)) + " " + operand_name(m, q.a1);
}

/// 代数化简的结果：要么是常数，要么等于某一侧的操作数。
struct Simplified {
  std::optional<std::int32_t> value;
  int side = -1;  ///< 0：等于左操作数；1：等于右操作数
};

std::optional<Simplified> simplify(QOp op, int l, int r, std::optional<std::int32_t> cl,
                                   std::optional<std::int32_t> cr) {
  auto is = [](std::optional<std::int32_t> c, std::int32_t v) { return c && *c == v; };
  switch (op) {
    case QOp::Add:
      if (is(cr, 0)) return Simplified{std::nullopt, 0};
      if (is(cl, 0)) return Simplified{std::nullopt, 1};
      break;
    case QOp::Sub:
      if (is(cr, 0)) return Simplified{std::nullopt, 0};
      if (l == r) return Simplified{0, -1};
      break;
    case QOp::Mul:
      if (is(cl, 0) || is(cr, 0)) return Simplified{0, -1};
      if (is(cr, 1)) return Simplified{std::nullopt, 0};
      if (is(cl, 1)) return Simplified{std::nullopt, 1};
      break;
    case QOp::Div:
      if (is(cr, 1)) return Simplified{std::nullopt, 0};
      break;
    case QOp::Mod:
      if (is(cr, 1) || is(cr, -1)) return Simplified{0, -1};
      break;
    default: break;
  }
  return std::nullopt;
}

class BlockRewriter {
 public:
  BlockRewriter(const Module& m, Function& f, std::vector<Remark>& remarks)
      : m_(m), f_(f), remarks_(remarks), dag_(m) {}

  void run(std::size_t i);
  bool changed() const { return changed_; }
  const Dag& dag() const { return dag_; }

 private:
  void note(RemarkKind kind, std::size_t i, std::string message);
  int use(std::size_t i, Operand& x);
  void forget_text(const Operand& x);
  void define(std::size_t i, Quad& q, int n);
  void to_copy(Quad& q, const Operand& from);
  void arithmetic(std::size_t i, Quad& q);
  void call(std::size_t i);
  std::string name(const Operand& x) const { return operand_name(m_, x); }

  const Module& m_;
  Function& f_;
  std::vector<Remark>& remarks_;
  Dag dag_;
  bool changed_ = false;
  // 以下只为“为什么没做”的备注服务。
  std::map<Text, std::size_t> seen_;                            // 表达式 → 在第几条算过
  std::map<Text, std::pair<std::size_t, std::size_t>> killed_;  // 被 call 作废：(算过的位置, call 的位置)
  std::map<Var, std::pair<std::int32_t, std::size_t>> lost_;    // call 前已知的常数：(值, call 的位置)
};

void BlockRewriter::note(RemarkKind kind, std::size_t i, std::string message) {
  remarks_.push_back(Remark{kind, kPass, f_.proc, static_cast<std::uint32_t>(i), f_.code[i].prov,
                            std::move(message)});
}

// 取操作数对应的结点，并尽量把操作数换成更好的形式。
int BlockRewriter::use(std::size_t i, Operand& x) {
  const auto v = as_var(m_, x);
  const int n = dag_.node_of(x);
  if (!v) return n;  // 字面量、const 符号本来就是常数
  if (auto it = lost_.find(*v); it != lost_.end()) {
    note(RemarkKind::Missed, i,
         "第 " + std::to_string(it->second.second) + " 条 call 可能改写 " + name(x) +
             "，不能沿用它之前的已知值 " + std::to_string(it->second.first));
    lost_.erase(it);
  }
  if (const auto c = dag_.constant_value(n)) {
    note(RemarkKind::Applied, i, "常量传播：" + name(x) + " 此处的值已知为 " + std::to_string(*c));
    x = Operand::constant(*c);
    changed_ = true;
  } else if (v->temp) {
    // 复写传播：临时量换成持有同一个值的变量（或更早的临时量），原临时量的赋值往往随之无用。
    if (const auto h = dag_.holder(n); h && !(*h == *v)) {
      note(RemarkKind::Applied, i,
           "复写传播：" + name(x) + " 与 " + var_name(m_, *h) + " 的值相同，改用 " +
               var_name(m_, *h));
      x = to_operand(*h);
      changed_ = true;
    }
  }
  return n;
}

// x 被重新定值：以 x 为运算对象的旧表达式不再与新表达式“同文”。
void BlockRewriter::forget_text(const Operand& x) {
  const auto v = as_var(m_, x);
  if (!v) return;
  lost_.erase(*v);
  std::erase_if(seen_, [&x](const auto& e) { return mentions(e.first, x); });
  std::erase_if(killed_, [&x](const auto& e) { return mentions(e.first, x); });
}

// 课件 DAG 算法第 4 步：把被赋值的标识符挂到结点 n 上。
void BlockRewriter::define(std::size_t i, Quad& q, int n) {
  forget_text(q.res);
  if (dag_.attach(q.res, n)) {
    note(RemarkKind::Applied, i, "删除冗余赋值：" + name(q.res) + " 已经是这个值");
    q = Quad{QOp::Nop, {}, {}, {}, q.prov};
    changed_ = true;
  }
}

void BlockRewriter::to_copy(Quad& q, const Operand& from) {
  q.op = QOp::Assign;
  q.a1 = from;
  q.a2 = Operand::none();
  changed_ = true;
}

void BlockRewriter::arithmetic(std::size_t i, Quad& q) {
  const Text text = text_of(q);
  const int l = use(i, q.a1);
  const int r = is_binary(q.op) ? use(i, q.a2) : -1;
  const auto cl = dag_.constant_value(l);
  const auto cr = r >= 0 ? dag_.constant_value(r) : std::optional<std::int32_t>{0};
  const std::string shown = expr_text(m_, q);

  // 第 2 步：合并已知量。
  if (cl && cr) {
    if (const auto v = fold(q.op, *cl, *cr)) {
      note(RemarkKind::Applied, i, "合并已知量：" + shown + " = " + std::to_string(*v));
      to_copy(q, Operand::constant(*v));
      define(i, q, dag_.constant(*v));
      return;
    }
    note(RemarkKind::Missed, i, "除数为 0：" + shown + " 不在编译期计算，保留运行时错误");
  }

  if (const auto s = simplify(q.op, l, r, cl, cr)) {
    if (s->value) {
      note(RemarkKind::Applied, i, "代数化简：" + shown + " = " + std::to_string(*s->value));
      to_copy(q, Operand::constant(*s->value));
      define(i, q, dag_.constant(*s->value));
    } else {
      const Operand from = s->side == 0 ? q.a1 : q.a2;
      note(RemarkKind::Applied, i, "代数化简：" + shown + " = " + name(from));
      to_copy(q, from);
      define(i, q, s->side == 0 ? l : r);
    }
    return;
  }

  // 第 3 步：找公共子表达式。
  if (const auto found = dag_.find(q.op, l, r)) {
    if (const auto h = dag_.holder(*found)) {
      note(RemarkKind::Applied, i,
           "删除公共子表达式：" + shown + " 前面已经算过，直接用 " + var_name(m_, *h));
      to_copy(q, to_operand(*h));
    } else {
      note(RemarkKind::Missed, i, shown + " 前面算过，但保存结果的单元都已被改写，只能重算");
    }
    define(i, q, *found);
    return;
  }
  if (auto it = killed_.find(text); it != killed_.end()) {
    note(RemarkKind::Missed, i,
         shown + " 在第 " + std::to_string(it->second.first) + " 条算过，但第 " +
             std::to_string(it->second.second) + " 条 call 可能改写了其中的变量，不能复用");
    killed_.erase(it);
  }
  define(i, q, dag_.make(q.op, l, r));
  if (!mentions(text, q.res)) seen_[text] = i;
}

void BlockRewriter::call(std::size_t i) {
  for (const auto& [v, n] : dag_.forget_variables())
    if (const auto c = dag_.constant_value(n)) lost_[v] = {*c, i};
  for (const auto& [text, at] : seen_)
    if (mentions_symbol(text)) killed_[text] = {at, i};
  std::erase_if(seen_, [](const auto& e) { return mentions_symbol(e.first); });
}

void BlockRewriter::run(std::size_t i) {
  Quad& q = f_.code[i];
  switch (q.op) {
    case QOp::Assign: {
      const int n = use(i, q.a1);
      define(i, q, n);
      break;
    }
    case QOp::Read:
      forget_text(q.res);
      dag_.input(q.res);
      break;
    case QOp::Write:
    case QOp::Param:
    case QOp::RetVal: use(i, q.a1); break;
    case QOp::Call:
      call(i);
      if (q.res.kind != Operand::Kind::None) {
        forget_text(q.res);
        dag_.input(q.res);
      }
      break;
    case QOp::LoadIdx:
      use(i, q.a2);
      forget_text(q.res);
      dag_.input(q.res);
      break;
    case QOp::StoreIdx:
      use(i, q.a2);
      use(i, q.res);
      break;
    case QOp::AddrOf:
      forget_text(q.res);
      dag_.input(q.res);
      break;
    case QOp::LoadInd:
      use(i, q.a1);
      forget_text(q.res);
      dag_.input(q.res);
      break;
    case QOp::StoreInd:
      use(i, q.a1);
      use(i, q.a2);
      call(i);
      break;
    default:
      if (is_arith(q.op)) {
        arithmetic(i, q);
      } else if (is_conditional(q.op)) {
        use(i, q.a1);
        if (q.op != QOp::Jz) use(i, q.a2);
      }
      break;
  }
}

}  // namespace

std::vector<Dag> optimize_blocks(const Module& m, Function& f, std::vector<Remark>& remarks,
                                 bool& changed) {
  std::vector<Dag> dags;
  if (f.code.empty()) return dags;
  const FlowGraph g = build_flow_graph(f);
  for (const BasicBlock& b : g.blocks) {
    BlockRewriter w(m, f, remarks);
    for (std::size_t i = b.begin; i < b.end; ++i) w.run(i);
    if (w.changed()) changed = true;
    dags.push_back(w.dag());
  }
  return dags;
}

bool run_local(Module& m, std::vector<Remark>& remarks) {
  bool changed = false;
  for (Function& f : m.functions) {
    if (has_extended_quads(f)) continue;
    optimize_blocks(m, f, remarks, changed);
    if (compact(f)) changed = true;
  }
  return changed;
}

std::string dump_dags(const Module& m, std::size_t index) {
  Module copy = m;
  Function& f = copy.functions.at(index);
  const FlowGraph g = build_flow_graph(f);
  std::vector<Remark> ignored;
  bool changed = false;
  const auto dags = optimize_blocks(copy, f, ignored, changed);
  std::ostringstream out;
  for (std::size_t k = 0; k < dags.size(); ++k)
    out << 'B' << k << " [" << g.blocks[k].begin << ", " << g.blocks[k].end << ")\n"
        << dags[k].dump();
  return out.str();
}

}  // namespace pl0::opt
