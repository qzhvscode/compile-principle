#include "quad_util.hpp"

#include <limits>

namespace pl0::opt {

namespace {
const Symbol* symbol_of(const Module& m, std::int64_t id) {
  if (id < 0 || static_cast<std::uint64_t>(id) >= m.symbols.size()) return nullptr;
  return &m.symbols[static_cast<std::size_t>(id)];
}
}  // namespace

bool is_conditional(QOp op) noexcept {
  switch (op) {
    case QOp::JEq:
    case QOp::JNe:
    case QOp::JLt:
    case QOp::JLe:
    case QOp::JGt:
    case QOp::JGe:
    case QOp::Jz: return true;
    default: return false;
  }
}

bool is_jump(QOp op) noexcept { return op == QOp::Jmp || is_conditional(op); }

bool is_binary(QOp op) noexcept {
  return op == QOp::Add || op == QOp::Sub || op == QOp::Mul || op == QOp::Div || op == QOp::Mod;
}

bool is_arith(QOp op) noexcept { return is_binary(op) || op == QOp::Neg || op == QOp::Odd; }

bool is_extended_op(QOp op) noexcept {
  switch (op) {
    case QOp::RetVal:
    case QOp::LoadIdx:
    case QOp::StoreIdx:
    case QOp::AddrOf:
    case QOp::LoadInd:
    case QOp::StoreInd: return true;
    default: return false;
  }
}

bool is_extended_quad(const Quad& q) noexcept {
  return is_extended_op(q.op) || (q.op == QOp::Call && q.res.kind != Operand::Kind::None);
}

std::optional<std::uint32_t> first_extended_quad(const Function& f) noexcept {
  for (std::size_t i = 0; i < f.code.size(); ++i) {
    if (is_extended_quad(f.code[i])) return static_cast<std::uint32_t>(i);
  }
  return std::nullopt;
}

bool has_extended_quads(const Function& f) noexcept { return first_extended_quad(f).has_value(); }

std::string_view qop_name(QOp op) noexcept {
  switch (op) {
    case QOp::Add: return "+";
    case QOp::Sub: return "-";
    case QOp::Mul: return "*";
    case QOp::Div: return "/";
    case QOp::Mod: return "mod";
    case QOp::Neg: return "neg";
    case QOp::Odd: return "odd";
    case QOp::Assign: return ":=";
    case QOp::Jmp: return "j";
    case QOp::JEq: return "j=";
    case QOp::JNe: return "j<>";
    case QOp::JLt: return "j<";
    case QOp::JLe: return "j<=";
    case QOp::JGt: return "j>";
    case QOp::JGe: return "j>=";
    case QOp::Jz: return "jz";
    case QOp::Label: return "label";
    case QOp::Param: return "param";
    case QOp::Call: return "call";
    case QOp::Ret: return "ret";
    case QOp::Enter: return "enter";
    case QOp::Read: return "read";
    case QOp::Write: return "write";
    case QOp::Nop: return "nop";
    case QOp::RetVal: return "retval";
    case QOp::LoadIdx: return "loadidx";
    case QOp::StoreIdx: return "storeidx";
    case QOp::AddrOf: return "addr";
    case QOp::LoadInd: return "loadind";
    case QOp::StoreInd: return "storeind";
  }
  return "?";
}

std::optional<Var> as_var(const Module& m, const Operand& x) {
  if (x.kind == Operand::Kind::Temp) return Var{true, x.value};
  if (x.kind == Operand::Kind::Sym) {
    const Symbol* s = symbol_of(m, x.value);
    if (s && (s->kind == SymKind::Var || s->kind == SymKind::Param || s->kind == SymKind::RefParam))
      return Var{false, x.value};
  }
  return std::nullopt;
}

Operand to_operand(Var v) {
  return v.temp ? Operand::temp(v.id) : Operand::sym(static_cast<SymId>(v.id));
}

std::string operand_name(const Module& m, const Operand& x) {
  switch (x.kind) {
    case Operand::Kind::None: return "-";
    case Operand::Kind::Const: return std::to_string(x.value);
    case Operand::Kind::Temp: return "t" + std::to_string(x.value);
    case Operand::Kind::Label: return "L" + std::to_string(x.value);
    case Operand::Kind::QuadIndex: return "(" + std::to_string(x.value) + ")";
    case Operand::Kind::Sym: {
      const Symbol* s = symbol_of(m, x.value);
      return s && !s->name.empty() ? s->name : "s" + std::to_string(x.value);
    }
  }
  return "?";
}

std::string var_name(const Module& m, Var v) { return operand_name(m, to_operand(v)); }

std::string quad_text(const Module& m, const Quad& q) {
  return "(" + std::string(qop_name(q.op)) + ", " + operand_name(m, q.a1) + ", " +
         operand_name(m, q.a2) + ", " + operand_name(m, q.res) + ")";
}

std::int32_t wrap32(std::int64_t v) noexcept {
  return static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(v)));
}

std::optional<std::int32_t> fold(QOp op, std::int32_t a, std::int32_t b) noexcept {
  // 在 64 位里算再回绕到 32 位：加减乘不会溢出 64 位，INT_MIN / -1 = 2^31 回绕后正好是 INT_MIN。
  const std::int64_t x = a;
  const std::int64_t y = b;
  switch (op) {
    case QOp::Add: return wrap32(x + y);
    case QOp::Sub: return wrap32(x - y);
    case QOp::Mul: return wrap32(x * y);
    case QOp::Div:
      if (y == 0) return std::nullopt;
      return wrap32(x / y);  // C++ 整除向零截断，与语言定义一致
    case QOp::Mod:
      if (y == 0) return std::nullopt;
      return wrap32(x % y);  // 余数与被除数同号
    case QOp::Neg: return wrap32(-x);
    case QOp::Odd: return x % 2 != 0 ? 1 : 0;
    default: return std::nullopt;
  }
}

bool holds(QOp op, std::int32_t a, std::int32_t b) noexcept {
  switch (op) {
    case QOp::JEq: return a == b;
    case QOp::JNe: return a != b;
    case QOp::JLt: return a < b;
    case QOp::JLe: return a <= b;
    case QOp::JGt: return a > b;
    case QOp::JGe: return a >= b;
    case QOp::Jz: return a == 0;
    default: return false;
  }
}

std::optional<std::int32_t> constant_of(const Module& m, const Operand& x) {
  std::int64_t v = 0;
  if (x.kind == Operand::Kind::Const) {
    v = x.value;
  } else if (x.kind == Operand::Kind::Sym) {
    const Symbol* s = symbol_of(m, x.value);
    if (!s || s->kind != SymKind::Const) return std::nullopt;
    v = s->value;
  } else {
    return std::nullopt;
  }
  if (v < std::numeric_limits<std::int32_t>::min() || v > std::numeric_limits<std::int32_t>::max())
    return std::nullopt;
  return static_cast<std::int32_t>(v);
}

}  // namespace pl0::opt
