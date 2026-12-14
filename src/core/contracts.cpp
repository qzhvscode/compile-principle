// 公共契约中需要实现体的小函数（名字表等）。
// 改这里的任何编号都要同时改 docs/contracts.md 与 tests/unit/test_contracts.cpp，并经四人同意。
#include <array>
#include <string>

#include "pl0/instr.hpp"
#include "pl0/token.hpp"

namespace pl0 {

std::string_view token_kind_name(TokenKind k) noexcept {
  static constexpr std::array<std::string_view, static_cast<std::size_t>(TokenKind::Count_)> kNames = {
      "EOF",     "ERROR",   "IDENT",     "INTEGER",
      "program", "const",   "var",       "procedure", "begin", "end",
      "if",      "then",    "else",      "while",     "do",    "call",
      "read",    "write",   "odd",
      "+",       "-",       "*",         "/",
      "=",       "<>",      "<",         "<=",        ">",     ">=",
      ":=",
      "(",       ")",       ",",         ";",
  };
  const auto i = static_cast<std::size_t>(k);
  return i < kNames.size() ? kNames[i] : std::string_view{"?"};
}

std::string_view op_name(Op op) noexcept {
  static constexpr std::array<std::string_view, 13> kNames = {
      "LIT", "OPR", "LOD", "STO", "CAL", "INT", "JMP", "JPC", "RED", "WRT",
      "LDA", "LDI", "STI",
  };
  const auto i = static_cast<std::size_t>(op);
  return i < kNames.size() ? kNames[i] : std::string_view{"???"};
}

bool is_extension(Op op) noexcept {
  return op == Op::LDA || op == Op::LDI || op == Op::STI;
}

std::string_view opr_name(std::int32_t a) noexcept {
  switch (a) {
    case 0:  return "ret";
    case 1:  return "neg";
    case 2:  return "+";
    case 3:  return "-";
    case 4:  return "*";
    case 5:  return "/";
    case 6:  return "odd";
    case 7:  return "mod";
    case 8:  return "=";
    case 9:  return "<>";
    case 10: return "<";
    case 11: return ">=";
    case 12: return ">";
    case 13: return "<=";
    default: return "?";
  }
}

std::string to_string(const Instr& ins) {
  std::string s{op_name(ins.f)};
  s += ' ';
  s += std::to_string(ins.l);
  s += ',';
  s += std::to_string(ins.a);
  return s;
}

}  // namespace pl0
