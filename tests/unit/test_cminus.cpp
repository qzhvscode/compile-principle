#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../src/cminus/bnf_map.hpp"
#include "../../src/cminus/event_check.hpp"
#include "../../src/cminus/grammar.hpp"
#include "../../src/cminus/lexer.hpp"
#include "../../src/cminus/parser.hpp"
#include "../../src/grammar/ll1.hpp"
#include "check.hpp"

namespace {
using namespace pl0;
using namespace pl0::cminus;
using K = TokenKind;
namespace fs = std::filesystem;

const auto kRoot = fs::path(__FILE__).parent_path().parent_path().parent_path();
const auto kCases = kRoot / "tests/cminus";

std::string read(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  return {std::istreambuf_iterator<char>{file}, {}};
}

class Diagnostics final : public DiagSink {
 public:
  void report(Diag diag) override { values.push_back(std::move(diag)); }
  std::vector<Diag> values;
};

class Trace final : public EventSink {
 public:
  Trace() { text.imbue(std::locale::classic()); }

  void on_event(const Event& event) override {
    check.on_event(event);
    switch (event.kind) {
      case EventKind::Enter:
        text << "ENTER " << cm_nonterm_name(static_cast<CmNontermId>(event.id));
        break;
      case EventKind::Exit:
        text << "EXIT " << cm_nonterm_name(static_cast<CmNontermId>(event.id));
        break;
      case EventKind::Token:
        text << "TOKEN " << cminus_token_name(event.token->kind) << ' ';
        if (event.token->kind == K::Ident || event.token->kind == K::Integer) {
          text << event.token->lexeme;
        } else {
          text << '-';
        }
        text << ' ';
        range(event.range);
        break;
      case EventKind::Action: {
        text << "ACTION ";
        bool upper = true;
        for (char ch : cm_action_name(static_cast<CmActionId>(event.id)).substr(1)) {
          if (ch == '_') {
            upper = true;
          } else {
            text << (upper ? static_cast<char>(ch - 'a' + 'A') : ch);
            upper = false;
          }
        }
        text << ' ';
        position(event.range.begin);
        break;
      }
      case EventKind::Error:
        text << "ERROR " << event.id << ' ';
        range(event.range);
        errors.push_back(event.id);
        break;
    }
    text << '\n';
  }

  EventCheck check;
  std::ostringstream text;
  std::vector<std::uint16_t> errors;

 private:
  void position(SourcePos pos) { text << pos.line << ':' << pos.col; }
  void range(SourceRange value) {
    position(value.begin);
    text << '-';
    position(value.end);
  }
};

}  // namespace

TEST_CASE("C− 词法：六个关键字、ASCII ID/NUM、注释与 C− 运算符") {
  const std::string_view source =
      "begin var procedure int void return if else while Int x12 /* outer /* inner\r\n"
      "*/ == != = < <= > >= / + - * ; , ( ) [ ] { }";
  NameTable names;
  Diagnostics diags;
  CMinusLexer lexer(source, names, diags, 7);
  const std::array expected{
      K::Ident, K::Ident, K::Ident, K::KwInt, K::KwVoid, K::KwReturn, K::KwIf, K::KwElse,
      K::KwWhile, K::Ident, K::Ident, K::Integer, K::Eq, K::Ne, K::Assign, K::Lt, K::Le, K::Gt,
      K::Ge, K::Slash, K::Plus, K::Minus, K::Star, K::Semicolon, K::Comma, K::LParen, K::RParen,
      K::LBracket, K::RBracket, K::LBrace, K::RBrace, K::Eof,
  };
  const std::array spellings{
      "begin", "var", "procedure", "int", "void", "return", "if", "else", "while", "Int",
      "x", "12", "==", "!=", "=", "<", "<=", ">", ">=", "/", "+", "-", "*", ";", ",", "(",
      ")", "[", "]", "{", "}", "",
  };
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const auto token = lexer.next();
    CHECK(token.kind == expected[i]);
    CHECK_EQ(token.lexeme, std::string(spellings[i]));
    CHECK_EQ(token.range.file, 7U);
    if (i == 12) {
      CHECK_EQ(token.range.begin.line, 2U);
      CHECK_EQ(token.range.begin.col, 4U);
    }
    if (token.kind == K::Integer) CHECK_EQ(token.value, 12);
  }
  CHECK(diags.values.empty());
  const auto eof = lexer.next();
  CHECK(eof.kind == K::Eof);
  CHECK_EQ(eof.range.begin.offset, eof.range.end.offset);
}

TEST_CASE("C− 文法：内嵌同步、编号与动作唯一、仅悬空 else 一处冲突") {
  auto text = read(kRoot / "grammar/cminus.grammar");
  std::erase(text, '\r');
  CHECK_EQ(std::string_view(text), embedded_cminus_grammar());
  const auto& grammar = cminus_grammar();
  CHECK_EQ(grammar.nonterminals().size(), static_cast<std::size_t>(CmNontermId::Count_) - 1001);
  for (std::size_t i = 0; i < grammar.nonterminals().size(); ++i) {
    const auto id = static_cast<CmNontermId>(1001 + i);
    CHECK_EQ(cm_nonterm_name(id), std::string_view(grammar.nonterminals()[i]));
  }

  std::array<int, static_cast<std::size_t>(CmActionId::Count_) - 1001> actions{};
  for (const auto& production : grammar.productions()) {
    for (const auto& name : production.actions) {
      const auto id = cminus_action(name);
      CHECK(id.has_value());
      if (id) ++actions[static_cast<std::size_t>(*id) - 1001];
    }
  }
  CHECK(std::ranges::all_of(actions, [](int occurrences) { return occurrences == 1; }));

  grammar::LL1Table table;
  CHECK(grammar::LL1Table::build(grammar, table));
  CHECK_EQ(table.conflicts().size(), std::size_t{1});
  if (!table.conflicts().empty()) {
    const auto& conflict = table.conflicts().front();
    CHECK_EQ(conflict.nontermName, std::string("ElseOpt"));
    CHECK(conflict.lookahead == K::KwElse);
    const auto choice = table.entry(conflict.nonterm, K::KwElse);
    CHECK(choice >= 0);
    if (choice >= 0) {
      const auto& chosen = grammar.productions()[static_cast<std::size_t>(choice)];
      CHECK(!chosen.rhs.empty() && chosen.rhs.front().text == "else");
    }
  }
}

TEST_CASE("C− 合法样例：事件逐字节一致，29 条 BNF 全候选覆盖") {
  BnfCoverage coverage;
  const fs::path kCasesActive = kRoot / "tests/cases/cminus";
  for (std::string_view name : {"gcd", "sort", "coverage"}) {
    const auto dir = name == "coverage" ? (kCases / name) : (kCasesActive / name);
    const auto source = read(dir / "prog.cm");
    const auto expected = read(dir / "expected-events.txt");
    CHECK(!source.empty() && !expected.empty());
    NameTable names;
    Diagnostics diags;
    CMinusLexer lexer(source, names, diags);
    Trace trace;
    CMinusParser parser(nullptr, &coverage);
    parser.parse(lexer, trace, diags);
    CHECK(diags.values.empty());
    for (const auto& violation : trace.check.finish()) {
      std::cerr << name << ": " << violation.message << '\n';
      CHECK(false);
    }
    CHECK_EQ(trace.text.str(), expected);
  }

  const auto counts = bnf_alternative_counts();
  CHECK_EQ(counts.size(), std::size_t{29});
  for (const auto& production : cminus_grammar().productions()) {
    CHECK(!original_candidates(production.index).empty());
  }
  std::size_t total = 0;
  for (unsigned rule = 1; rule <= counts.size(); ++rule) {
    for (unsigned alternative = 1; alternative <= counts[rule - 1]; ++alternative) {
      const BnfCandidate candidate{rule, alternative};
      CHECK(!rewritten_productions(candidate).empty());
      if (coverage.hits(candidate) == 0) std::cerr << "未覆盖 " << rule << '.' << alternative << '\n';
      CHECK(coverage.hits(candidate) > 0);
      ++total;
    }
  }
  CHECK_EQ(coverage.covered_rules(), std::size_t{29});
  CHECK_EQ(coverage.covered_alternatives(), total);
  std::cout << cm_coverage_report(coverage);
}

TEST_CASE("C− 负例：12 个精确诊断及恢复事件") {
  struct Case {
    std::string_view name;
    DiagCode code;
    std::uint32_t offset;
    std::uint32_t width;
    std::string_view message;
  };
  const std::array cases{
      Case{"e2001-bracket", 2001, 7, 1, "期待 ]，读到 ;"},
      Case{"e2002-name", 2002, 4, 1, "期待 IDENT，读到 ;"},
      Case{"e2003-semicolon", 2003, 24, 1, "期待 ;，读到 }"},
      Case{"e2004-right-paren", 2004, 24, 1, "期待 )，读到 ;"},
      Case{"e2009-expression", 2009, 22, 1, "期待 表达式，读到 ;"},
      Case{"e2010-statement", 2010, 25, 1, "期待 语句，读到 }"},
      Case{"e2012-trailing", 2012, 7, 1, "期待 EOF，读到 )"},
      Case{"e2013-left-paren", 2013, 24, 1, "期待 (，读到 NUM"},
      Case{"e2014-number", 2014, 6, 1, "期待 NUM，读到 IDENT"},
      Case{"e1001-bang", 1001, 4, 1, "非法字符"},
      Case{"e1003-overflow", 1003, 6, 10, "整数字面量超出 32 位范围"},
      Case{"e1004-comment", 1004, 7, 2, "注释缺少 */"},
  };
  std::vector<Token> scanned;
  CMinusParser parser(&scanned);
  for (const auto& item : cases) {
    const auto source = read(kCases / "syntax" / (std::string(item.name) + ".cm"));
    CHECK(!source.empty());
    NameTable names;
    Diagnostics diags;
    CMinusLexer lexer(source, names, diags);
    Trace trace;
    parser.parse(lexer, trace, diags);
    if (diags.values.size() != 1) std::cerr << item.name << '\n';
    CHECK_EQ(diags.values.size(), std::size_t{1});
    if (!diags.values.empty()) {
      const auto& diag = diags.values.front();
      CHECK_EQ(diag.code, item.code);
      CHECK_EQ(diag.range.begin.offset, item.offset);
      CHECK_EQ(diag.range.end.offset, item.offset + item.width);
      CHECK_EQ(diag.range.begin.line, 1U);
      CHECK_EQ(diag.range.begin.col, item.offset + 1);
      CHECK_EQ(diag.message, std::string(item.message));
    }
    for (const auto& violation : trace.check.finish()) {
      std::cerr << item.name << ": " << violation.message << '\n';
      CHECK(false);
    }
    if (item.code >= 2000) CHECK(trace.errors == std::vector<std::uint16_t>{item.code});
    else CHECK(trace.errors.empty());
    if (item.code == 1003) {
      const auto number = std::ranges::find(scanned, K::Integer, &Token::kind);
      CHECK(number != scanned.end());
      if (number != scanned.end()) CHECK_EQ(number->value, 0);
    }
    if (item.code == 2009) CHECK(trace.text.str().find("ACTION Call") != std::string::npos);
  }
}

TEST_CASE("C− 事件守护：拒绝错误动作宿主、错误锚点和未配对退出") {
  EventCheck check;
  const SourceRange start{{}, {1, 1, 0}, {1, 1, 0}};
  const SourceRange later{{}, {1, 2, 1}, {1, 2, 1}};
  check.on_event({EventKind::Enter, static_cast<std::uint16_t>(CmNontermId::Program), nullptr, start});
  check.on_event({EventKind::Action, static_cast<std::uint16_t>(CmActionId::Param), nullptr, later});
  check.on_event({EventKind::Exit, static_cast<std::uint16_t>(CmNontermId::Factor), nullptr, start});
  CHECK(check.finish().size() >= 3);
}
