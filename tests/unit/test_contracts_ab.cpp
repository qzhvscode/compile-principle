#include <array>
#include <string_view>
#include <utility>

#include "check.hpp"
#include "pl0/diag.hpp"
#include "pl0/event.hpp"
#include "pl0/quad.hpp"

using namespace pl0;

TEST_CASE("契约：严格模式的既有种别码保持原值") {
  CHECK_EQ(static_cast<int>(TokenKind::Eof), 0);
  CHECK_EQ(static_cast<int>(TokenKind::Error), 1);
  CHECK_EQ(static_cast<int>(TokenKind::Ident), 2);
  CHECK_EQ(static_cast<int>(TokenKind::Integer), 3);
  CHECK_EQ(static_cast<int>(TokenKind::KwProgram), 4);
  CHECK_EQ(static_cast<int>(TokenKind::KwConst), 5);
  CHECK_EQ(static_cast<int>(TokenKind::KwVar), 6);
  CHECK_EQ(static_cast<int>(TokenKind::KwProcedure), 7);
  CHECK_EQ(static_cast<int>(TokenKind::KwBegin), 8);
  CHECK_EQ(static_cast<int>(TokenKind::KwEnd), 9);
  CHECK_EQ(static_cast<int>(TokenKind::KwIf), 10);
  CHECK_EQ(static_cast<int>(TokenKind::KwThen), 11);
  CHECK_EQ(static_cast<int>(TokenKind::KwElse), 12);
  CHECK_EQ(static_cast<int>(TokenKind::KwWhile), 13);
  CHECK_EQ(static_cast<int>(TokenKind::KwDo), 14);
  CHECK_EQ(static_cast<int>(TokenKind::KwCall), 15);
  CHECK_EQ(static_cast<int>(TokenKind::KwRead), 16);
  CHECK_EQ(static_cast<int>(TokenKind::KwWrite), 17);
  CHECK_EQ(static_cast<int>(TokenKind::KwOdd), 18);
  CHECK_EQ(static_cast<int>(TokenKind::Plus), 19);
  CHECK_EQ(static_cast<int>(TokenKind::Minus), 20);
  CHECK_EQ(static_cast<int>(TokenKind::Star), 21);
  CHECK_EQ(static_cast<int>(TokenKind::Slash), 22);
  CHECK_EQ(static_cast<int>(TokenKind::Eq), 23);
  CHECK_EQ(static_cast<int>(TokenKind::Ne), 24);
  CHECK_EQ(static_cast<int>(TokenKind::Lt), 25);
  CHECK_EQ(static_cast<int>(TokenKind::Le), 26);
  CHECK_EQ(static_cast<int>(TokenKind::Gt), 27);
  CHECK_EQ(static_cast<int>(TokenKind::Ge), 28);
  CHECK_EQ(static_cast<int>(TokenKind::Assign), 29);
  CHECK_EQ(static_cast<int>(TokenKind::LParen), 30);
  CHECK_EQ(static_cast<int>(TokenKind::RParen), 31);
  CHECK_EQ(static_cast<int>(TokenKind::Comma), 32);
  CHECK_EQ(static_cast<int>(TokenKind::Semicolon), 33);
  CHECK_EQ(static_cast<int>(TokenKind::Count_), 41);
}

TEST_CASE("契约：非终结符编号与严格文法左部顺序一致") {
  constexpr std::array nonterms = {
      std::pair{NontermId::Prog, "Prog"},
      std::pair{NontermId::Block, "Block"},
      std::pair{NontermId::ConstOpt, "ConstOpt"},
      std::pair{NontermId::ConstItem, "ConstItem"},
      std::pair{NontermId::ConstTail, "ConstTail"},
      std::pair{NontermId::VarOpt, "VarOpt"},
      std::pair{NontermId::VarItem, "VarItem"},
      std::pair{NontermId::VarTail, "VarTail"},
      std::pair{NontermId::ProcOpt, "ProcOpt"},
      std::pair{NontermId::ProcItem, "ProcItem"},
      std::pair{NontermId::ProcTail, "ProcTail"},
      std::pair{NontermId::FormalOpt, "FormalOpt"},
      std::pair{NontermId::FormalItem, "FormalItem"},
      std::pair{NontermId::FormalTail, "FormalTail"},
      std::pair{NontermId::Body, "Body"},
      std::pair{NontermId::StatementTail, "StatementTail"},
      std::pair{NontermId::Statement, "Statement"},
      std::pair{NontermId::ElseOpt, "ElseOpt"},
      std::pair{NontermId::ActualOpt, "ActualOpt"},
      std::pair{NontermId::ActualItem, "ActualItem"},
      std::pair{NontermId::ActualTail, "ActualTail"},
      std::pair{NontermId::ReadItem, "ReadItem"},
      std::pair{NontermId::ReadTail, "ReadTail"},
      std::pair{NontermId::WriteItem, "WriteItem"},
      std::pair{NontermId::WriteTail, "WriteTail"},
      std::pair{NontermId::Condition, "Condition"},
      std::pair{NontermId::RelOp, "RelOp"},
      std::pair{NontermId::Exp, "Exp"},
      std::pair{NontermId::SignOpt, "SignOpt"},
      std::pair{NontermId::AddTail, "AddTail"},
      std::pair{NontermId::AddOp, "AddOp"},
      std::pair{NontermId::Term, "Term"},
      std::pair{NontermId::MulTail, "MulTail"},
      std::pair{NontermId::MulOp, "MulOp"},
      std::pair{NontermId::Factor, "Factor"},
  };
  CHECK_EQ(static_cast<std::size_t>(NontermId::Count_), nonterms.size() + 1);
  std::uint16_t id = 1;
  for (const auto& [nonterm, name] : nonterms) {
    CHECK_EQ(static_cast<std::uint16_t>(nonterm), id);
    CHECK_EQ(nonterm_name(nonterm), name);
    ++id;
  }
  CHECK_EQ(nonterm_name(static_cast<NontermId>(0)), "?");
  CHECK_EQ(nonterm_name(NontermId::Count_), "?");
}

TEST_CASE("契约：规范事件及语义动作编号") {
  CHECK_EQ(static_cast<int>(EventKind::Token), 0);
  CHECK_EQ(static_cast<int>(EventKind::Enter), 1);
  CHECK_EQ(static_cast<int>(EventKind::Exit), 2);
  CHECK_EQ(static_cast<int>(EventKind::Action), 3);
  CHECK_EQ(static_cast<int>(EventKind::Error), 4);
  constexpr std::array actions = {
      std::pair{ActionId::ProgramBegin, "@program_begin"},
      std::pair{ActionId::ProgramEnd, "@program_end"},
      std::pair{ActionId::DeclareConst, "@declare_const"},
      std::pair{ActionId::DeclareVar, "@declare_var"},
      std::pair{ActionId::ProcBegin, "@proc_begin"},
      std::pair{ActionId::DeclareParam, "@declare_param"},
      std::pair{ActionId::BlockReady, "@block_ready"},
      std::pair{ActionId::ProcEnd, "@proc_end"},
      std::pair{ActionId::Assign, "@assign"},
      std::pair{ActionId::IfThen, "@if_then"},
      std::pair{ActionId::IfElse, "@if_else"},
      std::pair{ActionId::IfEnd, "@if_end"},
      std::pair{ActionId::WhileHead, "@while_head"},
      std::pair{ActionId::WhileDo, "@while_do"},
      std::pair{ActionId::WhileEnd, "@while_end"},
      std::pair{ActionId::Argument, "@argument"},
      std::pair{ActionId::Call, "@call"},
      std::pair{ActionId::Read, "@read"},
      std::pair{ActionId::Write, "@write"},
      std::pair{ActionId::Compare, "@compare"},
      std::pair{ActionId::TestOdd, "@test_odd"},
      std::pair{ActionId::ApplySign, "@apply_sign"},
      std::pair{ActionId::Additive, "@additive"},
      std::pair{ActionId::Multiplicative, "@multiplicative"},
      std::pair{ActionId::LoadName, "@load_name"},
      std::pair{ActionId::LoadInteger, "@load_integer"},
  };
  CHECK_EQ(static_cast<std::size_t>(ActionId::Count_), actions.size() + 1);
  std::uint16_t id = 1;
  for (const auto& [action, name] : actions) {
    CHECK_EQ(static_cast<std::uint16_t>(action), id);
    CHECK_EQ(action_name(action), name);
    ++id;
  }
  CHECK_EQ(action_name(static_cast<ActionId>(0)), "?");
  CHECK_EQ(action_name(ActionId::Count_), "?");
}

TEST_CASE("契约：词法、语法和静态语义诊断编号") {
  CHECK_EQ(diag_code::kInvalidCharacter, 1001);
  CHECK_EQ(diag_code::kIncompleteAssign, 1002);
  CHECK_EQ(diag_code::kIntegerOutOfRange, 1003);
  CHECK_EQ(diag_code::kUnterminatedComment, 1004);
  CHECK_EQ(diag_code::kUnexpectedToken, 2001);
  CHECK_EQ(diag_code::kExpectedIdentifier, 2002);
  CHECK_EQ(diag_code::kExpectedSemicolon, 2003);
  CHECK_EQ(diag_code::kExpectedRParen, 2004);
  CHECK_EQ(diag_code::kExpectedThen, 2005);
  CHECK_EQ(diag_code::kExpectedDo, 2006);
  CHECK_EQ(diag_code::kExpectedEnd, 2007);
  CHECK_EQ(diag_code::kExpectedAssign, 2008);
  CHECK_EQ(diag_code::kExpectedExpression, 2009);
  CHECK_EQ(diag_code::kExpectedStatement, 2010);
  CHECK_EQ(diag_code::kExpectedRelation, 2011);
  CHECK_EQ(diag_code::kTrailingToken, 2012);
  CHECK_EQ(diag_code::kExpectedLParen, 2013);
  CHECK_EQ(diag_code::kExpectedInteger, 2014);
  CHECK_EQ(diag_code::kUndeclaredName, 3001);
  CHECK_EQ(diag_code::kDuplicateDeclaration, 3002);
  CHECK_EQ(diag_code::kNotWritable, 3003);
  CHECK_EQ(diag_code::kNotCallable, 3004);
  CHECK_EQ(diag_code::kNotAValue, 3005);
  CHECK_EQ(diag_code::kArgumentMismatch, 3006);
  CHECK_EQ(diag_code::kKnownZeroDivisor, 3007);
  CHECK_EQ(diag_code::kUnusedDeclaration, 3008);
  CHECK_EQ(diag_code::kShadowedDeclaration, 3009);
}

TEST_CASE("契约：四元式编号和前端跳转目标") {
  CHECK_EQ(static_cast<int>(QOp::Add), 0);
  CHECK_EQ(static_cast<int>(QOp::Sub), 1);
  CHECK_EQ(static_cast<int>(QOp::Mul), 2);
  CHECK_EQ(static_cast<int>(QOp::Div), 3);
  CHECK_EQ(static_cast<int>(QOp::Mod), 4);
  CHECK_EQ(static_cast<int>(QOp::Neg), 5);
  CHECK_EQ(static_cast<int>(QOp::Odd), 6);
  CHECK_EQ(static_cast<int>(QOp::Assign), 7);
  CHECK_EQ(static_cast<int>(QOp::Jmp), 8);
  CHECK_EQ(static_cast<int>(QOp::JEq), 9);
  CHECK_EQ(static_cast<int>(QOp::JNe), 10);
  CHECK_EQ(static_cast<int>(QOp::JLt), 11);
  CHECK_EQ(static_cast<int>(QOp::JLe), 12);
  CHECK_EQ(static_cast<int>(QOp::JGt), 13);
  CHECK_EQ(static_cast<int>(QOp::JGe), 14);
  CHECK_EQ(static_cast<int>(QOp::Jz), 15);
  CHECK_EQ(static_cast<int>(QOp::Label), 16);
  CHECK_EQ(static_cast<int>(QOp::Param), 17);
  CHECK_EQ(static_cast<int>(QOp::Call), 18);
  CHECK_EQ(static_cast<int>(QOp::Ret), 19);
  CHECK_EQ(static_cast<int>(QOp::Enter), 20);
  CHECK_EQ(static_cast<int>(QOp::Read), 21);
  CHECK_EQ(static_cast<int>(QOp::Write), 22);
  CHECK_EQ(static_cast<int>(QOp::Nop), 23);
  const auto label = Operand::label(0);
  const auto target = Operand::quad_index(0);
  const Quad pending{QOp::Jmp, Operand::none(), Operand::none(), Operand::none(), kNoProv};
  CHECK(label.kind == Operand::Kind::Label);
  CHECK(target.kind == Operand::Kind::QuadIndex);
  CHECK(pending.res.kind == Operand::Kind::None);
  CHECK(static_cast<int>(Operand::Kind::Label) == 4);
  CHECK(static_cast<int>(Operand::Kind::QuadIndex) == 5);
  CHECK_EQ(target.value, 0);
}
