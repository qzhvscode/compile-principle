/*
 * 程序名：quad_util.cpp
 * 所属模块：代码优化（C 负责）
 * 功能：quad_util.hpp 里各个小函数的实现。
 * 主要函数：as_var      操作数 → 单元（临时量或变量）
 *           constant_of 操作数 → 常数值
 *           fold        编译时计算 a op b（合并已知量要用）
 *           holds       编译时判断条件跳转成不成立
 * 输入：四元式的操作数、运算符
 * 输出：判断结果、计算结果、可读的文字
 * 作者：刘通良（C）    日期：2026-12-14
 */
#include "quad_util.hpp"

namespace pl0::opt {

// 符号表下标对应的符号，下标不对时返回空指针
static const Symbol* find_symbol(const Module& m, long long id) {
  if (id < 0 || id >= (long long)m.symbols.size()) return nullptr;
  return &m.symbols[(std::size_t)id];
}

bool is_conditional(QOp op) {
  return op == QOp::JEq || op == QOp::JNe || op == QOp::JLt || op == QOp::JLe ||
         op == QOp::JGt || op == QOp::JGe || op == QOp::Jz;
}

bool is_jump(QOp op) { return op == QOp::Jmp || is_conditional(op); }

bool is_binary(QOp op) {
  return op == QOp::Add || op == QOp::Sub || op == QOp::Mul || op == QOp::Div || op == QOp::Mod;
}

bool is_arith(QOp op) { return is_binary(op) || op == QOp::Neg || op == QOp::Odd; }

bool is_extended_op(QOp op) {
  return op == QOp::RetVal || op == QOp::LoadIdx || op == QOp::StoreIdx || op == QOp::AddrOf ||
         op == QOp::LoadInd || op == QOp::StoreInd;
}

bool is_extended_quad(const Quad& q) {
  return is_extended_op(q.op) || (q.op == QOp::Call && q.res.kind != Operand::Kind::None);
}

bool first_extended_quad(const Function& f, std::size_t& index) {
  for (std::size_t i = 0; i < f.code.size(); i++) {
    if (is_extended_quad(f.code[i])) {
      index = i;
      return true;
    }
  }
  return false;
}

bool has_extended_quads(const Function& f) {
  std::size_t index = 0;
  return first_extended_quad(f, index);
}

std::string qop_name(QOp op) {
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

bool Var::operator<(const Var& other) const {
  if (temp != other.temp) return temp < other.temp;
  return id < other.id;
}

bool Var::operator==(const Var& other) const { return temp == other.temp && id == other.id; }

bool as_var(const Module& m, const Operand& x, Var& v) {
  if (x.kind == Operand::Kind::Temp) {
    v.temp = true;
    v.id = x.value;
    return true;
  }
  if (x.kind == Operand::Kind::Sym) {
    const Symbol* s = find_symbol(m, x.value);
    if (s != nullptr && (s->kind == SymKind::Var || s->kind == SymKind::Param ||
                         s->kind == SymKind::RefParam)) {  // RefParam：扩展的引用形参
      v.temp = false;
      v.id = x.value;
      return true;
    }
  }
  return false;
}

Operand to_operand(const Var& v) {
  if (v.temp) return Operand::temp(v.id);
  return Operand::sym((SymId)v.id);
}

std::string operand_name(const Module& m, const Operand& x) {
  switch (x.kind) {
    case Operand::Kind::None: return "-";
    case Operand::Kind::Const: return std::to_string(x.value);
    case Operand::Kind::Temp: return "t" + std::to_string(x.value);
    case Operand::Kind::Label: return "L" + std::to_string(x.value);
    case Operand::Kind::QuadIndex: return "(" + std::to_string(x.value) + ")";
    case Operand::Kind::Sym: {
      const Symbol* s = find_symbol(m, x.value);
      if (s != nullptr && !s->name.empty()) return s->name;
      return "s" + std::to_string(x.value);
    }
  }
  return "?";
}

std::string var_name(const Module& m, const Var& v) { return operand_name(m, to_operand(v)); }

std::string quad_text(const Module& m, const Quad& q) {
  return "(" + qop_name(q.op) + ", " + operand_name(m, q.a1) + ", " + operand_name(m, q.a2) +
         ", " + operand_name(m, q.res) + ")";
}

int wrap32(long long v) {
  // 转成 unsigned int 时只留下低 32 位，再当成有符号数解释
  unsigned int low = (unsigned int)v;
  return (int)low;
}

/*
 * 函数：fold
 * 功能：在编译时算出 a op b 的值，“合并已知量”时用
 * 输入：op 运算符；a、b 两个运算对象（单目运算不看 b）
 * 输出：返回 true 表示算出来了，结果放在 result 里；除数为 0 返回 false
 * 实现思想：先在 long long 里算，再截成 32 位，这样和 D 的虚拟机算出来的结果一样。
 *           除数为 0 时不在编译时算，否则运行时的“除数为 0”错误就被吞掉了
 */
bool fold(QOp op, int a, int b, int& result) {
  // 先在 long long 里算，再回绕到 32 位。加减乘都不会超出 64 位；
  // INT_MIN / -1 得 2^31，回绕后正好是 INT_MIN，和虚拟机一样
  long long x = a;
  long long y = b;
  switch (op) {
    case QOp::Add: result = wrap32(x + y); return true;
    case QOp::Sub: result = wrap32(x - y); return true;
    case QOp::Mul: result = wrap32(x * y); return true;
    case QOp::Div:
      if (y == 0) return false;
      result = wrap32(x / y);  // C++ 的整除向零截断，和语言定义一样
      return true;
    case QOp::Mod:
      if (y == 0) return false;
      result = wrap32(x % y);  // 余数和被除数同号
      return true;
    case QOp::Neg: result = wrap32(-x); return true;
    case QOp::Odd: result = (x % 2 != 0) ? 1 : 0; return true;
    default: return false;
  }
}

bool holds(QOp op, int a, int b) {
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

/*
 * 函数：constant_of
 * 功能：判断操作数是不是常数
 * 输入：m 整个程序（要查符号表）；x 操作数
 * 输出：是数字或 const 常量、并且在 32 位范围内时返回 true，值放在 value 里
 * 实现思想：数字直接取值；符号要到符号表里看它是不是 const，是的话取它的值
 */
bool constant_of(const Module& m, const Operand& x, int& value) {
  long long v = 0;
  if (x.kind == Operand::Kind::Const) {
    v = x.value;
  } else if (x.kind == Operand::Kind::Sym) {
    const Symbol* s = find_symbol(m, x.value);
    if (s == nullptr || s->kind != SymKind::Const) return false;
    v = s->value;
  } else {
    return false;
  }
  if (v < -2147483648LL || v > 2147483647LL) return false;  // 超出 32 位的不当成常数
  value = (int)v;
  return true;
}

Quad nop_of(const Quad& q) {
  Quad nop;  // op 默认就是 Nop
  nop.prov = q.prov;
  return nop;
}

void add_remark(std::vector<Remark>& remarks, const char* pass, RemarkKind kind,
                const Function& f, std::size_t i, const std::string& message) {
  Remark r;
  r.kind = kind;
  r.pass = pass;
  r.proc = f.proc;
  r.quad = (std::uint32_t)i;
  r.prov = f.code[i].prov;
  r.message = message;
  remarks.push_back(r);
}

}  // namespace pl0::opt
