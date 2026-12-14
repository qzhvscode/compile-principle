// tests/unit/test_opg.cpp —— 算符优先（引擎④）的优先关系表与「表驱动」证据。
//
// 引擎④ 是表达式子分析器：非表达式部分与引擎①同构，只有 Exp 用算符优先栈。
// 验收两件事：
//   1. FIRSTVT/LASTVT 与优先关系表本身正确（* / 高于 + -、左结合、括号最低）；
//   2. 解析结果完全由表决定 —— 含优先级/括号/一元符号的表达式与引擎①逐条相同。

#include <filesystem>
#include <string>
#include <string_view>

#include "../../src/grammar/opg.hpp"
#include "../../src/parse/opg_parser.hpp"
#include "../../src/parse/recursive_descent.hpp"
#include "../../src/pipeline/pipeline.hpp"
#include "check.hpp"

namespace {

using namespace pl0;
using namespace pl0::pipeline;
using K = TokenKind;
using grammar::OpgRelation;
using grammar::OpgTable;

std::string grammar_path() {
  return (std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "grammar" /
          "pl0.grammar")
      .string();
}

bool has(const std::vector<TokenKind>& set, TokenKind kind) {
  for (const TokenKind item : set) {
    if (item == kind) return true;
  }
  return false;
}

}  // namespace

TEST_CASE("算符优先：FIRSTVT/LASTVT 从左递归子文法算出（课件 S38–S40）") {
  const OpgTable table = OpgTable::build();
  // 0 = E，1 = T，2 = F。
  const auto& firstvt_e = table.firstvt().at(0);
  const auto& firstvt_t = table.firstvt().at(1);
  const auto& firstvt_f = table.firstvt().at(2);
  const auto& lastvt_e = table.lastvt().at(0);
  const auto& lastvt_t = table.lastvt().at(1);

  // FIRSTVT(E) ⊇ FIRSTVT(T) ⊇ FIRSTVT(F)：加减乘除都能出现在表达式最左。
  CHECK(has(firstvt_e, K::Plus));
  CHECK(has(firstvt_e, K::Star));
  CHECK(has(firstvt_e, K::LParen));
  CHECK(has(firstvt_e, K::Ident));
  CHECK(has(firstvt_t, K::Star));
  CHECK(!has(firstvt_t, K::Plus));  // 项不能以加减开头
  CHECK(has(firstvt_f, K::LParen));
  CHECK(!has(firstvt_f, K::Star));  // 因子不能以运算符开头

  // LASTVT 镜像：表达式最右可以是操作数或右括号。
  CHECK(has(lastvt_e, K::RParen));
  CHECK(has(lastvt_e, K::Ident));
  CHECK(has(lastvt_t, K::Star));
  CHECK(has(lastvt_t, K::RParen));
  CHECK(!has(lastvt_t, K::Plus));
}

TEST_CASE("算符优先：优先关系表体现乘除高于加减、左结合、括号最低") {
  const OpgTable table = OpgTable::build();

  // + ⋖ *：读入 * 时先移进，乘除先算。
  CHECK(table.relation(K::Plus, K::Star) == OpgRelation::Less);
  CHECK(table.relation(K::Minus, K::Star) == OpgRelation::Less);
  // * ⋗ +：栈顶是 * 时先归约，再处理 +。
  CHECK(table.relation(K::Star, K::Plus) == OpgRelation::Greater);
  CHECK(table.relation(K::Slash, K::Minus) == OpgRelation::Greater);
  // 同级左结合：都归约，不右结合。
  CHECK(table.relation(K::Plus, K::Plus) == OpgRelation::Greater);
  CHECK(table.relation(K::Star, K::Star) == OpgRelation::Greater);
  // 操作数高于任何运算符；括号把整个子表达式包住。
  CHECK(table.relation(K::Ident, K::Star) == OpgRelation::Greater);
  CHECK(table.relation(K::Integer, K::Plus) == OpgRelation::Greater);
  CHECK(table.relation(K::LParen, K::Plus) == OpgRelation::Less);
  CHECK(table.relation(K::Star, K::RParen) == OpgRelation::Greater);
}

TEST_CASE("算符优先：含优先级、括号、一元符号的表达式与引擎①逐条相同") {
  const std::string_view sources[] = {
      // 纯优先级：1+2*3 必须与递归下降归约成同一棵树
      "program p;\nbegin\n  write(1 + 2 * 3)\nend\n",
      // 括号改变结合
      "program p;\nbegin\n  write((1 + 2) * 3)\nend\n",
      // 左结合连写
      "program p;\nvar a\nbegin\n  a := 1 - 2 - 3 + 4 * 5 / 6\nend\n",
      // 一元符号（SignOpt）与二元元算符混用
      "program p;\nvar a\nbegin\n  a := -a * (a - 2) / 3 + 4\nend\n",
      // 条件里的表达式、实参里的表达式
      "program p;\nvar a\nprocedure q(x);\nbegin\n  write(x)\nend\nbegin\n"
      "  a := 1;\n  if a * 2 >= 3 + 1 then call q(-(a + 1))\nend\n",
  };

  parse::RecursiveDescentParser recursive;
  parse::OPGParser opg(nullptr, grammar_path());
  CHECK(opg.ready());

  for (const std::string_view source : sources) {
    const auto mine = compile_source(source, recursive, {.record_events = true});
    const auto theirs = compile_source(source, opg, {.record_events = true});
    // 语法层的判据只看错误（未使用之类的警告不影响事件流）。
    for (const Diag& diag : theirs.diags) CHECK(diag.severity != Severity::Error);
    CHECK_EQ(theirs.events_text, mine.events_text);
    CHECK_EQ(theirs.recorded_events.size(), mine.recorded_events.size());
  }
}
