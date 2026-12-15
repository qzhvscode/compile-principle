// tests/unit/test_grammar.cpp —— 文法工具（FIRST/FOLLOW/SELECT、LL(1) 表、冲突报告）。
//
// 验收（主审 a/grammar-tools）：
//   * 读 main 的文法格式（@action、带引号的终结符、ε）；
//   * 应当只报悬空 else 一个冲突。
//
// 关键的一致性要求：解析出来的非终结符编号必须与 include/pl0/event.hpp 里
// 锁定的 NontermId 一致 —— 文法文件是事实来源，编号是契约，两者必须对齐。

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/core/random.hpp"
#include "../../src/grammar/grammar.hpp"
#include "../../src/grammar/ll1.hpp"
#include "check.hpp"

namespace {

using namespace pl0;
using namespace pl0::grammar;
using namespace std::string_view_literals;

std::filesystem::path grammar_file() {
  return std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "grammar" /
         "pl0.grammar";
}

Grammar load_grammar() {
  Grammar grammar;
  std::string error;
  const auto path = grammar_file().string();
  if (!Grammar::load(path, grammar, error)) throw std::runtime_error(error);
  return grammar;
}

TokenKind kind_of(std::string_view name) {
  const auto kind = token_kind_from_name(name);
  if (!kind) throw std::runtime_error("未登记的终结符");
  return *kind;
}

bool has(const TerminalSet& set, std::string_view name) { return set.contains(kind_of(name)); }

}  // namespace

TEST_CASE("文法工具：非终结符编号与契约锁定的 NontermId 一致") {
  const Grammar grammar = load_grammar();
  CHECK_EQ(grammar.nonterminals().size(), std::size_t{35});
  CHECK_EQ(grammar.productions().size(), std::size_t{69});
  CHECK_EQ(grammar.actions().size(), std::size_t{26});

  // 编号按左部首次出现的顺序，与 event.hpp 的 NontermId 逐个对齐。
  for (std::size_t i = 0; i < grammar.nonterminals().size(); ++i) {
    const auto id = static_cast<std::uint16_t>(i + 1);
    CHECK_EQ(grammar.nonterminals()[i], std::string(nonterm_name(static_cast<NontermId>(id))));
  }
  CHECK_EQ(grammar.start(), static_cast<std::uint16_t>(NontermId::Prog));
}

TEST_CASE("文法工具：动作符号解析且位置保留") {
  const Grammar grammar = load_grammar();
  // 动作名与契约里的 ActionId 对齐。
  for (const std::string& action : grammar.actions()) {
    bool known = false;
    for (std::uint16_t id = 1; id < static_cast<std::uint16_t>(ActionId::Count_); ++id) {
      if (action_name(static_cast<ActionId>(id)) == "@" + action) known = true;
    }
    CHECK(known);
  }
  // 每个动作在文件里只出现一次；一条产生式可以有两个动作（如 @if_then 与 @if_end）。
  std::size_t total = 0;
  for (const Production& production : grammar.productions()) {
    total += production.actions.size();
  }
  CHECK_EQ(total, grammar.actions().size());
  // 'if' 那条产生式确实带两个动作，且顺序与文件一致。
  for (const Production& production : grammar.productions()) {
    if (production.lhsName != "Statement" || production.actions.size() != 2) continue;
    CHECK_EQ(production.actions[0], std::string("if_then"));
    CHECK_EQ(production.actions[1], std::string("if_end"));
  }
}

TEST_CASE("文法工具：FIRST / FOLLOW / SELECT 的关键取值") {
  const Grammar grammar = load_grammar();
  const auto nt = [](NontermId id) { return static_cast<std::uint16_t>(id); };

  const TerminalSet& first_prog = grammar.first(nt(NontermId::Prog));
  CHECK(has(first_prog, "program"));
  CHECK_EQ(first_prog.list().size(), std::size_t{1});

  const TerminalSet& first_block = grammar.first(nt(NontermId::Block));
  CHECK(has(first_block, "const"));
  CHECK(has(first_block, "var"));
  CHECK(has(first_block, "procedure"));
  CHECK(has(first_block, "begin"));
  CHECK_EQ(first_block.list().size(), std::size_t{4});

  const TerminalSet& first_statement = grammar.first(nt(NontermId::Statement));
  CHECK(has(first_statement, "IDENT"));
  CHECK(has(first_statement, "if"));
  CHECK(has(first_statement, "while"));
  CHECK(has(first_statement, "call"));
  CHECK(has(first_statement, "begin"));
  CHECK(has(first_statement, "read"));
  CHECK(has(first_statement, "write"));
  CHECK_EQ(first_statement.list().size(), std::size_t{7});

  const TerminalSet& first_factor = grammar.first(nt(NontermId::Factor));
  CHECK(has(first_factor, "IDENT"));
  CHECK(has(first_factor, "INTEGER"));
  CHECK(has(first_factor, "("));
  CHECK_EQ(first_factor.list().size(), std::size_t{3});

  // FOLLOW(Prog) = {EOF}
  const TerminalSet& follow_prog = grammar.follow(nt(NontermId::Prog));
  CHECK(has(follow_prog, "EOF"));
  CHECK_EQ(follow_prog.list().size(), std::size_t{1});

  // FOLLOW(ElseOpt) 含 else —— 这正是悬空 else 冲突的来源。
  CHECK(has(grammar.follow(nt(NontermId::ElseOpt)), "else"));
  // FOLLOW(Factor) 含各种算符与右括号。
  const TerminalSet& follow_factor = grammar.follow(nt(NontermId::Factor));
  CHECK(has(follow_factor, "+"));
  CHECK(has(follow_factor, "*"));
  CHECK(has(follow_factor, ")"));
  CHECK(has(follow_factor, ";"));

  // 可空性
  CHECK(grammar.nullable(nt(NontermId::ConstOpt)));
  CHECK(grammar.nullable(nt(NontermId::ElseOpt)));
  CHECK(!grammar.nullable(nt(NontermId::Statement)));

  // SELECT(A→α) = FIRST(α) ∪（α 可空时 FOLLOW(A)）
  for (const Production& production : grammar.productions()) {
    const TerminalSet select = grammar.select(production);
    if (production.lhs == nt(NontermId::ElseOpt) && production.rhs.empty()) {
      // 空产生式的 SELECT 就是 FOLLOW(ElseOpt)，其中含 else —— 悬空 else 冲突的来源。
      CHECK(has(select, "else"));
      CHECK(has(select, "end"));
    }
    if (production.lhs == nt(NontermId::ElseOpt) && !production.rhs.empty()) {
      // 'else' Statement 的 SELECT 只有 else。
      CHECK(has(select, "else"));
      CHECK_EQ(select.list().size(), std::size_t{1});
    }
  }
}

TEST_CASE("文法工具：LL(1) 表只报悬空 else 一个冲突") {
  const Grammar grammar = load_grammar();
  LL1Table table;
  CHECK(LL1Table::build(grammar, table));

  CHECK_EQ(table.conflicts().size(), std::size_t{1});
  if (!table.conflicts().empty()) {
    const Conflict& conflict = table.conflicts().front();
    CHECK(conflict.kind == Conflict::Kind::ShiftReduce);
    CHECK_EQ(conflict.nonterm, static_cast<std::uint16_t>(NontermId::ElseOpt));
    CHECK_EQ(conflict.nontermName, std::string("ElseOpt"));
    CHECK(conflict.lookahead == TokenKind::KwElse);
  }

  // 冲突格上确实有两个候选。
  const auto else_opt = static_cast<std::uint16_t>(NontermId::ElseOpt);
  CHECK(table.entry(else_opt, TokenKind::KwElse) >= 0);
}

TEST_CASE("文法工具：LL(1) 表的若干关键格") {
  const Grammar grammar = load_grammar();
  LL1Table table;
  CHECK(LL1Table::build(grammar, table));

  const auto nt = [](NontermId id) { return static_cast<std::uint16_t>(id); };
  // Statement 的 7 个候选式分别落在 7 个不同的前瞻符上。
  CHECK(table.entry(nt(NontermId::Statement), TokenKind::Ident) >= 0);
  CHECK(table.entry(nt(NontermId::Statement), TokenKind::KwIf) >= 0);
  CHECK(table.entry(nt(NontermId::Statement), TokenKind::KwWhile) >= 0);
  CHECK(table.entry(nt(NontermId::Statement), TokenKind::KwCall) >= 0);
  CHECK(table.entry(nt(NontermId::Statement), TokenKind::KwBegin) >= 0);
  CHECK(table.entry(nt(NontermId::Statement), TokenKind::KwRead) >= 0);
  CHECK(table.entry(nt(NontermId::Statement), TokenKind::KwWrite) >= 0);
  // Factor 的三个候选式。
  CHECK(table.entry(nt(NontermId::Factor), TokenKind::Ident) >= 0);
  CHECK(table.entry(nt(NontermId::Factor), TokenKind::Integer) >= 0);
  CHECK(table.entry(nt(NontermId::Factor), TokenKind::LParen) >= 0);
  // RelOp 的 6 个关系运算符。
  for (const auto kind : {TokenKind::Eq, TokenKind::Ne, TokenKind::Lt, TokenKind::Le,
                          TokenKind::Gt, TokenKind::Ge}) {
    CHECK(table.entry(nt(NontermId::RelOp), kind) >= 0);
  }
  // 不可用的格返回 -1。
  CHECK_EQ(table.entry(nt(NontermId::Factor), TokenKind::KwWhile), -1);
}

TEST_CASE("内嵌文法与源文法逐字节同步（更新时运行 python3 tools/embed_grammar.py）") {
  std::ifstream input(grammar_file(), std::ios::binary);
  CHECK(static_cast<bool>(input));
  std::string source{std::istreambuf_iterator<char>{input}, {}};
  std::erase(source, '\r');
  CHECK_EQ(std::string_view{source}, embedded_pl0_grammar());
}

TEST_CASE("文法 %terminal 只在当前文法内生效，PL/0 集合和产生式指纹固定") {
  Grammar grammar;
  std::string error;
  CHECK(Grammar::load_text("%terminal '==' Eq\n%terminal '!=' Ne\n%terminal '=' Assign\n"
                           "Example -> '==' '!=' '='\n", grammar, error));
  CHECK_EQ(grammar.productions().size(), std::size_t{1});
  if (grammar.productions().size() != 1 || grammar.productions()[0].rhs.size() != 3) return;
  const auto& rhs = grammar.productions()[0].rhs;
  CHECK(rhs[0].id == static_cast<std::uint16_t>(TokenKind::Eq));
  CHECK(rhs[1].id == static_cast<std::uint16_t>(TokenKind::Ne));
  CHECK(rhs[2].id == static_cast<std::uint16_t>(TokenKind::Assign));
  CHECK(!Grammar::load_text("Example -> '=='\n", grammar, error));
  CHECK(!Grammar::load_text("%terminal '=' Unknown\nExample -> '='\n", grammar, error));
  CHECK(!Grammar::load_text("%terminal '=' Eq\n%terminal '=' Assign\nExample -> '='\n",
                            grammar, error));

  CHECK(Grammar::load_text(embedded_pl0_grammar(), grammar, error));
  CHECK_EQ(grammar.productions().size(), std::size_t{69});
  CHECK_EQ(grammar.terminals().size(), std::size_t{33});
  std::string signature;
  for (std::uint16_t id = 1; id <= grammar.nonterminals().size(); ++id) {
    signature += grammar.nonterminals()[id - 1] + grammar.first(id).to_string() +
                 grammar.follow(id).to_string() + "\n";
  }
  for (const auto& rule : grammar.productions()) {
    signature += rule.lhsName + " ->";
    for (const auto& symbol : rule.rhs) signature += " " + symbol.text;
    signature += grammar.select(rule).to_string() + "\n";
  }
  CHECK_EQ(fnv1a_64(signature), std::string("5e437e25afbee12f"));
  CHECK_EQ(static_cast<unsigned>(TokenKind::Semicolon), 33U);
  CHECK_EQ(static_cast<unsigned>(TokenKind::KwInt), 34U);
  CHECK_EQ(static_cast<unsigned>(TokenKind::RBrace), 40U);
}
