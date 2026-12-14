// 锁定公共契约中的编号（大纲规定的部分不得改动）。
// 这些测试失败 = 有人改了契约。改契约必须先在 docs/contracts.md 走变更流程。
#include "check.hpp"
#include "pl0/pl0.hpp"

using namespace pl0;

TEST_CASE("契约：十条指令的功能码顺序与大纲一致") {
  CHECK_EQ(op_name(Op::LIT), "LIT");
  CHECK_EQ(op_name(Op::OPR), "OPR");
  CHECK_EQ(op_name(Op::LOD), "LOD");
  CHECK_EQ(op_name(Op::STO), "STO");
  CHECK_EQ(op_name(Op::CAL), "CAL");
  CHECK_EQ(op_name(Op::INT), "INT");
  CHECK_EQ(op_name(Op::JMP), "JMP");
  CHECK_EQ(op_name(Op::JPC), "JPC");
  CHECK_EQ(op_name(Op::RED), "RED");
  CHECK_EQ(op_name(Op::WRT), "WRT");
  CHECK(!is_extension(Op::WRT));
  CHECK(is_extension(Op::LDA));
  CHECK(is_extension(Op::LDI));
  CHECK(is_extension(Op::STI));
}

TEST_CASE("契约：OPR 子码与大纲示例一致（2 为加，12 为大于）") {
  CHECK_EQ(static_cast<int>(Opr::Ret), 0);
  CHECK_EQ(static_cast<int>(Opr::Neg), 1);
  CHECK_EQ(static_cast<int>(Opr::Add), 2);
  CHECK_EQ(static_cast<int>(Opr::Sub), 3);
  CHECK_EQ(static_cast<int>(Opr::Mul), 4);
  CHECK_EQ(static_cast<int>(Opr::Div), 5);
  CHECK_EQ(static_cast<int>(Opr::Odd), 6);
  CHECK_EQ(static_cast<int>(Opr::Mod), 7);
  CHECK_EQ(static_cast<int>(Opr::Eq), 8);
  CHECK_EQ(static_cast<int>(Opr::Ne), 9);
  CHECK_EQ(static_cast<int>(Opr::Lt), 10);
  CHECK_EQ(static_cast<int>(Opr::Ge), 11);
  CHECK_EQ(static_cast<int>(Opr::Gt), 12);
  CHECK_EQ(static_cast<int>(Opr::Le), 13);
  CHECK_EQ(opr_name(12), ">");
  CHECK_EQ(opr_name(14), "?");
}

TEST_CASE("契约：活动记录连接单元 SL/DL/RA 与形参起始偏移") {
  CHECK_EQ(kSL, 0);
  CHECK_EQ(kDL, 1);
  CHECK_EQ(kRA, 2);
  CHECK_EQ(kFirstLocal, 3);
  CHECK_EQ(kRetSlot, -1);
}

TEST_CASE("契约：指令文本格式") {
  CHECK_EQ(to_string(Instr{Op::LOD, 1, 3}), "LOD 1,3");
  CHECK_EQ(to_string(Instr{Op::INT, 0, -4}), "INT 0,-4");
}

TEST_CASE("契约：种别码名字表完整") {
  for (int k = 0; k < static_cast<int>(TokenKind::Count_); ++k) {
    CHECK(token_kind_name(static_cast<TokenKind>(k)) != "?");
  }
  CHECK_EQ(token_kind_name(TokenKind::Assign), ":=");
  CHECK_EQ(token_kind_name(TokenKind::KwProcedure), "procedure");
}
