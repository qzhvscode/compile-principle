// 公共契约中需要实现体的小函数（名字表等）。
// 改这里的任何编号都要同时改 docs/contracts.md 与 tests/unit/test_contracts.cpp，并经四人同意。
#include <array>
#include <optional>
#include <string>

#include "pl0/cminus_event.hpp"
#include "pl0/event.hpp"
#include "pl0/instr.hpp"
#include "pl0/token.hpp"

namespace pl0 {

namespace {
constexpr std::array<std::string_view, static_cast<std::size_t>(TokenKind::Count_)> kTokenNames = {
    "EOF",     "ERROR",   "IDENT",     "INTEGER",
    "program", "const",   "var",       "procedure", "begin", "end",
    "if",      "then",    "else",      "while",     "do",    "call",
    "read",    "write",   "odd",
    "+",       "-",       "*",         "/",
    "=",       "<>",      "<",         "<=",        ">",     ">=",
    ":=",
    "(",       ")",       ",",         ";",
    "int",     "void",    "return",    "[",         "]",     "{",      "}",
};
}  // namespace

std::string_view token_kind_name(TokenKind k) noexcept {
  const auto i = static_cast<std::size_t>(k);
  return i < kTokenNames.size() ? kTokenNames[i] : std::string_view{"?"};
}

std::optional<TokenKind> token_kind_from_name(std::string_view name) noexcept {
  for (std::size_t i = 0; i < kTokenNames.size(); ++i) {
    if (kTokenNames[i] == name) return static_cast<TokenKind>(i);
  }
  return std::nullopt;
}

std::string_view cm_nonterm_name(CmNontermId id) noexcept {
  using namespace std::string_view_literals;
  constexpr std::array names = {
      "Program"sv,
      "DeclarationList"sv,
      "DeclarationTail"sv,
      "Declaration"sv,
      "DeclTail"sv,
      "TypeSpec"sv,
      "VariableTail"sv,
      "Params"sv,
      "VoidTail"sv,
      "ArrayMark"sv,
      "ParamTail"sv,
      "Param"sv,
      "CompoundStmt"sv,
      "LocalDeclarations"sv,
      "LocalDeclaration"sv,
      "StatementList"sv,
      "Statement"sv,
      "ExpressionStmt"sv,
      "SelectionStmt"sv,
      "ElseOpt"sv,
      "IterationStmt"sv,
      "ReturnStmt"sv,
      "ReturnTail"sv,
      "Expression"sv,
      "AssignTail"sv,
      "SimpleExpression"sv,
      "CompareTail"sv,
      "RelOp"sv,
      "AdditiveExpression"sv,
      "AddTail"sv,
      "AddOp"sv,
      "Term"sv,
      "MulTail"sv,
      "MulOp"sv,
      "Factor"sv,
      "FactorTail"sv,
      "Args"sv,
      "ArgList"sv,
      "ArgTail"sv,
      "Arg"sv,
  };
  static_assert(names.size() == static_cast<std::size_t>(CmNontermId::Count_) - 1001);
  const auto value = static_cast<std::size_t>(id);
  return value >= 1001 && value - 1001 < names.size() ? names[value - 1001] : "?"sv;
}

std::string_view cm_action_name(CmActionId id) noexcept {
  using namespace std::string_view_literals;
  constexpr std::array names = {
      "@program_begin"sv,
      "@program_end"sv,
      "@fun_begin"sv,
      "@param"sv,
      "@param_array"sv,
      "@fun_body"sv,
      "@fun_end"sv,
      "@var_decl"sv,
      "@array_decl"sv,
      "@block_begin"sv,
      "@block_end"sv,
      "@if_then"sv,
      "@if_else"sv,
      "@if_end"sv,
      "@while_head"sv,
      "@while_do"sv,
      "@while_end"sv,
      "@return_void"sv,
      "@return_value"sv,
      "@expr_stmt"sv,
      "@assign"sv,
      "@load_var"sv,
      "@load_elem"sv,
      "@call"sv,
      "@argument"sv,
      "@load_num"sv,
      "@additive"sv,
      "@multiplicative"sv,
      "@compare"sv,
  };
  static_assert(names.size() == static_cast<std::size_t>(CmActionId::Count_) - 1001);
  const auto value = static_cast<std::size_t>(id);
  return value >= 1001 && value - 1001 < names.size() ? names[value - 1001] : "?"sv;
}

std::string_view nonterm_name(NontermId id) noexcept {
  using namespace std::string_view_literals;
  static constexpr std::array kNames = {
      "?"sv,
      "Prog"sv,
      "Block"sv,
      "ConstOpt"sv,
      "ConstItem"sv,
      "ConstTail"sv,
      "VarOpt"sv,
      "VarItem"sv,
      "VarTail"sv,
      "ProcOpt"sv,
      "ProcItem"sv,
      "ProcTail"sv,
      "FormalOpt"sv,
      "FormalItem"sv,
      "FormalTail"sv,
      "Body"sv,
      "StatementTail"sv,
      "Statement"sv,
      "ElseOpt"sv,
      "ActualOpt"sv,
      "ActualItem"sv,
      "ActualTail"sv,
      "ReadItem"sv,
      "ReadTail"sv,
      "WriteItem"sv,
      "WriteTail"sv,
      "Condition"sv,
      "RelOp"sv,
      "Exp"sv,
      "SignOpt"sv,
      "AddTail"sv,
      "AddOp"sv,
      "Term"sv,
      "MulTail"sv,
      "MulOp"sv,
      "Factor"sv,
  };
  static_assert(kNames.size() == static_cast<std::size_t>(NontermId::Count_));
  const auto i = static_cast<std::size_t>(id);
  return i < kNames.size() ? kNames[i] : std::string_view{"?"};
}

std::string_view action_name(ActionId id) noexcept {
  using namespace std::string_view_literals;
  static constexpr std::array kNames = {
      "?"sv,
      "@program_begin"sv,
      "@program_end"sv,
      "@declare_const"sv,
      "@declare_var"sv,
      "@proc_begin"sv,
      "@declare_param"sv,
      "@block_ready"sv,
      "@proc_end"sv,
      "@assign"sv,
      "@if_then"sv,
      "@if_else"sv,
      "@if_end"sv,
      "@while_head"sv,
      "@while_do"sv,
      "@while_end"sv,
      "@argument"sv,
      "@call"sv,
      "@read"sv,
      "@write"sv,
      "@compare"sv,
      "@test_odd"sv,
      "@apply_sign"sv,
      "@additive"sv,
      "@multiplicative"sv,
      "@load_name"sv,
      "@load_integer"sv,
  };
  static_assert(kNames.size() == static_cast<std::size_t>(ActionId::Count_));
  const auto i = static_cast<std::size_t>(id);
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
