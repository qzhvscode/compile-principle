#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../src/lex/lexer.hpp"
#include "check.hpp"

namespace {

using namespace pl0;
using K = TokenKind;

class CollectedDiags : public DiagSink {
 public:
  void report(Diag diag) override { items.push_back(std::move(diag)); }

  std::vector<Diag> items;
};

struct ExpectedWord {
  K kind;
  std::string_view text;
  std::int64_t value = 0;
};

void check_word(const Token& token, ExpectedWord expected) {
  CHECK(token.kind == expected.kind);
  CHECK_EQ(token.lexeme, expected.text);
  CHECK_EQ(token.value, expected.value);
}

void check_pos(const SourcePos& pos, std::uint32_t line, std::uint32_t col, std::uint32_t offset) {
  CHECK_EQ(pos.line, line);
  CHECK_EQ(pos.col, col);
  CHECK_EQ(pos.offset, offset);
}

void check_diag(const Diag& diag, DiagCode code, std::uint32_t begin, std::uint32_t end) {
  CHECK_EQ(diag.code, code);
  CHECK(diag.severity == Severity::Error);
  CHECK_EQ(diag.range.begin.offset, begin);
  CHECK_EQ(diag.range.end.offset, end);
  CHECK(!diag.message.empty());
}

TEST_CASE("词法：全部关键字先读完标识符，再区分大小写查表") {
  NameTable names;
  CollectedDiags diags;
  Lexer lex(
      "program const var procedure begin end if then else while do call read write odd "
      "Program program1 Odd odd",
      names, diags);
  constexpr ExpectedWord expected[] = {
      {K::KwProgram, "program"}, {K::KwConst, "const"},
      {K::KwVar, "var"},         {K::KwProcedure, "procedure"},
      {K::KwBegin, "begin"},     {K::KwEnd, "end"},
      {K::KwIf, "if"},           {K::KwThen, "then"},
      {K::KwElse, "else"},       {K::KwWhile, "while"},
      {K::KwDo, "do"},           {K::KwCall, "call"},
      {K::KwRead, "read"},       {K::KwWrite, "write"},
      {K::KwOdd, "odd"},         {K::Ident, "Program", 0},
      {K::Ident, "program1", 1}, {K::Ident, "Odd", 2},
      {K::KwOdd, "odd"},         {K::Eof, ""},
  };
  for (const auto& word : expected) check_word(lex.next(), word);
  CHECK(diags.items.empty());
}

TEST_CASE("词法：全部运算符和界符采用最长匹配") {
  NameTable names;
  CollectedDiags diags;
  Lexer lex("+-*/=<> <=< >=>> :=(),; <<<=>", names, diags);
  constexpr ExpectedWord expected[] = {
      {K::Plus, "+"},      {K::Minus, "-"},   {K::Star, "*"},   {K::Slash, "/"},  {K::Eq, "="},
      {K::Ne, "<>"},       {K::Le, "<="},     {K::Lt, "<"},     {K::Ge, ">="},    {K::Gt, ">"},
      {K::Gt, ">"},        {K::Assign, ":="}, {K::LParen, "("}, {K::RParen, ")"}, {K::Comma, ","},
      {K::Semicolon, ";"}, {K::Lt, "<"},      {K::Lt, "<"},     {K::Le, "<="},    {K::Gt, ">"},
      {K::Eof, ""},
  };
  for (const auto& word : expected) check_word(lex.next(), word);
  CHECK(diags.items.empty());
}

TEST_CASE("词法：孤立冒号报告 E1002 后恢复到下一个单词") {
  NameTable names;
  CollectedDiags diags;
  Lexer lex("x:1 y:=2:", names, diags, 7);
  check_word(lex.next(), {K::Ident, "x", 0});
  CHECK(diags.items.empty());
  check_word(lex.next(), {K::Integer, "1", 1});
  check_word(lex.next(), {K::Ident, "y", 1});
  check_word(lex.next(), {K::Assign, ":="});
  check_word(lex.next(), {K::Integer, "2", 2});
  check_word(lex.next(), {K::Eof, ""});
  check_word(lex.next(), {K::Eof, ""});
  CHECK_EQ(diags.items.size(), 2U);
  if (diags.items.size() != 2) return;
  check_diag(diags.items[0], diag_code::kIncompleteAssign, 1, 2);
  check_diag(diags.items[1], diag_code::kIncompleteAssign, 8, 9);
  CHECK_EQ(diags.items[0].range.file, 7U);
}

TEST_CASE("词法：连续非法字节合并，UTF-8 和 NUL 均纳入报告区间") {
  NameTable names;
  CollectedDiags diags;
  const char source[] = "@#\xE4\xB8\xAD\0x_:=1? :%";
  Lexer lex(std::string_view{source, sizeof(source) - 1}, names, diags);
  const auto ident = lex.next();
  check_word(ident, {K::Ident, "x", 0});
  check_pos(ident.range.begin, 1, 7, 6);
  check_word(lex.next(), {K::Assign, ":="});
  check_word(lex.next(), {K::Integer, "1", 1});
  check_word(lex.next(), {K::Eof, ""});
  CHECK_EQ(diags.items.size(), 5U);
  if (diags.items.size() != 5) return;
  check_diag(diags.items[0], diag_code::kInvalidCharacter, 0, 6);
  check_pos(diags.items[0].range.end, 1, 7, 6);
  check_diag(diags.items[1], diag_code::kInvalidCharacter, 7, 8);
  check_diag(diags.items[2], diag_code::kInvalidCharacter, 11, 12);
  check_diag(diags.items[3], diag_code::kIncompleteAssign, 13, 14);
  check_diag(diags.items[4], diag_code::kInvalidCharacter, 14, 15);
}

TEST_CASE("词法：严格模式将注释定界符按普通源码处理") {
  NameTable names;
  CollectedDiags diags;
  Lexer lex("{x} (*y*) //z", names, diags);
  constexpr ExpectedWord expected[] = {
      {K::Ident, "x", 0}, {K::LParen, "("}, {K::Star, "*"},  {K::Ident, "y", 1}, {K::Star, "*"},
      {K::RParen, ")"},   {K::Slash, "/"},  {K::Slash, "/"}, {K::Ident, "z", 2}, {K::Eof, ""},
  };
  for (const auto& word : expected) check_word(lex.next(), word);
  CHECK_EQ(diags.items.size(), 2U);
  if (diags.items.size() != 2) return;
  check_diag(diags.items[0], diag_code::kInvalidCharacter, 0, 1);
  check_diag(diags.items[1], diag_code::kInvalidCharacter, 2, 3);
}

TEST_CASE("词法：整数边界、前导零和越界后继续扫描") {
  NameTable names;
  CollectedDiags diags;
  Lexer lex("0 2147483647 2147483648 99999999999999999999 0000000000000000000003 -1 x2", names,
            diags);
  constexpr ExpectedWord expected[] = {
      {K::Integer, "0", 0},
      {K::Integer, "2147483647", 2147483647},
      {K::Integer, "2147483648", 0},
      {K::Integer, "99999999999999999999", 0},
      {K::Integer, "0000000000000000000003", 3},
      {K::Minus, "-"},
      {K::Integer, "1", 1},
      {K::Ident, "x2", 0},
      {K::Eof, ""},
  };
  for (const auto& word : expected) check_word(lex.next(), word);
  CHECK_EQ(diags.items.size(), 2U);
  if (diags.items.size() != 2) return;
  check_diag(diags.items[0], diag_code::kIntegerOutOfRange, 13, 23);
  check_diag(diags.items[1], diag_code::kIntegerOutOfRange, 24, 44);
}

TEST_CASE("词法：Tab、CRLF、LF、单独 CR 和零宽 EOF 的位置") {
  NameTable names;
  CollectedDiags diags;
  Lexer lex(" \tx\r\n\t:=\r2\n", names, diags, 42);
  const auto name = lex.next();
  const auto assign = lex.next();
  const auto number = lex.next();
  const auto end = lex.next();
  check_word(name, {K::Ident, "x"});
  check_word(assign, {K::Assign, ":="});
  check_word(number, {K::Integer, "2", 2});
  check_word(end, {K::Eof, ""});
  for (const auto* token : {&name, &assign, &number, &end}) CHECK_EQ(token->range.file, 42U);
  check_pos(name.range.begin, 1, 3, 2);
  check_pos(name.range.end, 1, 4, 3);
  check_pos(assign.range.begin, 2, 2, 6);
  check_pos(assign.range.end, 2, 4, 8);
  check_pos(number.range.begin, 3, 1, 9);
  check_pos(number.range.end, 3, 2, 10);
  check_pos(end.range.begin, 4, 1, 11);
  check_pos(end.range.end, 4, 1, 11);

  Lexer empty({}, names, diags);
  const auto first_end = empty.next();
  check_word(first_end, {K::Eof, ""});
  check_pos(first_end.range.begin, 1, 1, 0);
  check_pos(first_end.range.end, 1, 1, 0);
  CHECK(diags.items.empty());
}

TEST_CASE("词法：名字按首次出现驻留，按编号查回原文") {
  NameTable names;
  CollectedDiags diags;
  Lexer lex("alpha beta alpha Alpha", names, diags);
  check_word(lex.next(), {K::Ident, "alpha", 0});
  check_word(lex.next(), {K::Ident, "beta", 1});
  check_word(lex.next(), {K::Ident, "alpha", 0});
  check_word(lex.next(), {K::Ident, "Alpha", 2});
  const auto first = names.lookup(0);
  CHECK(first.has_value());
  CHECK(names.lookup(1) == "beta");
  CHECK(names.lookup(2) == "Alpha");
  CHECK(!names.lookup(3).has_value());
  for (NameId id = 3; id < 512; ++id) {
    CHECK_EQ(names.intern("word" + std::to_string(id)), id);
  }
  CHECK_EQ(first.value_or(""), "alpha");
  CHECK_EQ(names.intern("alpha"), 0U);
  CHECK(diags.items.empty());
}

TEST_CASE("词法：阶乘契约样例逐词对齐，且零诊断") {
  const auto path = std::filesystem::path(__FILE__).parent_path().parent_path() /
                    "cases/m0/fact_recursive/prog.pl0";
  std::ifstream input(path, std::ios::binary);
  CHECK(input.is_open());
  if (!input) return;
  const std::string source{std::istreambuf_iterator<char>{input}, {}};
  NameTable names;
  CollectedDiags diags;
  Lexer lex(source, names, diags);
  constexpr ExpectedWord expected[] = {
      {K::KwProgram, "program"},
      {K::Ident, "demo", 0},
      {K::Semicolon, ";"},
      {K::KwConst, "const"},
      {K::Ident, "max", 1},
      {K::Assign, ":="},
      {K::Integer, "10", 10},
      {K::KwVar, "var"},
      {K::Ident, "n", 2},
      {K::Comma, ","},
      {K::Ident, "r", 3},
      {K::KwProcedure, "procedure"},
      {K::Ident, "fact", 4},
      {K::LParen, "("},
      {K::Ident, "k", 5},
      {K::RParen, ")"},
      {K::Semicolon, ";"},
      {K::KwBegin, "begin"},
      {K::KwIf, "if"},
      {K::Ident, "k", 5},
      {K::Le, "<="},
      {K::Integer, "1", 1},
      {K::KwThen, "then"},
      {K::Ident, "r", 3},
      {K::Assign, ":="},
      {K::Integer, "1", 1},
      {K::KwElse, "else"},
      {K::KwBegin, "begin"},
      {K::KwCall, "call"},
      {K::Ident, "fact", 4},
      {K::LParen, "("},
      {K::Ident, "k", 5},
      {K::Minus, "-"},
      {K::Integer, "1", 1},
      {K::RParen, ")"},
      {K::Semicolon, ";"},
      {K::Ident, "r", 3},
      {K::Assign, ":="},
      {K::Ident, "r", 3},
      {K::Star, "*"},
      {K::Ident, "k", 5},
      {K::KwEnd, "end"},
      {K::KwEnd, "end"},
      {K::KwBegin, "begin"},
      {K::KwRead, "read"},
      {K::LParen, "("},
      {K::Ident, "n", 2},
      {K::RParen, ")"},
      {K::Semicolon, ";"},
      {K::KwIf, "if"},
      {K::Ident, "n", 2},
      {K::Gt, ">"},
      {K::Ident, "max", 1},
      {K::KwThen, "then"},
      {K::KwWrite, "write"},
      {K::LParen, "("},
      {K::Integer, "0", 0},
      {K::RParen, ")"},
      {K::KwElse, "else"},
      {K::KwBegin, "begin"},
      {K::KwCall, "call"},
      {K::Ident, "fact", 4},
      {K::LParen, "("},
      {K::Ident, "n", 2},
      {K::RParen, ")"},
      {K::Semicolon, ";"},
      {K::KwWrite, "write"},
      {K::LParen, "("},
      {K::Ident, "r", 3},
      {K::RParen, ")"},
      {K::KwEnd, "end"},
      {K::KwEnd, "end"},
      {K::Eof, ""},
  };
  for (const auto& word : expected) {
    const auto token = lex.next();
    check_word(token, word);
    CHECK_EQ(token.range.end.offset - token.range.begin.offset, token.lexeme.size());
    CHECK_EQ(source.substr(token.range.begin.offset, token.lexeme.size()), word.text);
  }
  CHECK(diags.items.empty());
}

}  // namespace
