#pragma once

#include <cstdint>
#include <string_view>

#include "pl0/event.hpp"

namespace pl0 {

/// C− 非终结符按文法左部首次出现顺序编号。
enum class CmNontermId : std::uint16_t {
  Program = 1001,
  DeclarationList,
  DeclarationTail,
  Declaration,
  DeclTail,
  TypeSpec,
  VariableTail,
  Params,
  VoidTail,
  ArrayMark,
  ParamTail,
  Param,
  CompoundStmt,
  LocalDeclarations,
  LocalDeclaration,
  StatementList,
  Statement,
  ExpressionStmt,
  SelectionStmt,
  ElseOpt,
  IterationStmt,
  ReturnStmt,
  ReturnTail,
  Expression,
  AssignTail,
  SimpleExpression,
  CompareTail,
  RelOp,
  AdditiveExpression,
  AddTail,
  AddOp,
  Term,
  MulTail,
  MulOp,
  Factor,
  FactorTail,
  Args,
  ArgList,
  ArgTail,
  Arg,
  Count_,
};

/// C− 动作编号独立于 PL/0。
enum class CmActionId : std::uint16_t {
  ProgramBegin = 1001,
  ProgramEnd,
  FunBegin,
  Param,
  ParamArray,
  FunBody,
  FunEnd,
  VarDecl,
  ArrayDecl,
  BlockBegin,
  BlockEnd,
  IfThen,
  IfElse,
  IfEnd,
  WhileHead,
  WhileDo,
  WhileEnd,
  ReturnVoid,
  ReturnValue,
  ExprStmt,
  Assign,
  LoadVar,
  LoadElem,
  Call,
  Argument,
  LoadNum,
  Additive,
  Multiplicative,
  Compare,
  Count_,
};

std::string_view cm_nonterm_name(CmNontermId id) noexcept;
/// 返回含 @ 前缀的动作名。
std::string_view cm_action_name(CmActionId id) noexcept;

}  // namespace pl0
