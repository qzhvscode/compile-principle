#include "lexer.hpp"

#include <array>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace pl0 {
namespace {

using Kind = TokenKind;

bool is_letter(char ch) noexcept {
  return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

bool is_digit(char ch) noexcept {
  return ch >= '0' && ch <= '9';
}

bool is_whitespace(char ch) noexcept {
  return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

struct SymbolMatch {
  Kind kind = Kind::Error;
  std::uint32_t bytes = 0;
};

// 课件第 3 章 S10–S13 的超前搜索。输入符号首字节和一个超前字节，输出种别与长度。
// 单字符符号直接接受；关系符和冒号按第二个字节决定是否进入双字符终态。
SymbolMatch match_symbol(char first, char lookahead) noexcept {
  switch (first) {
    case '+': return {Kind::Plus, 1};
    case '-': return {Kind::Minus, 1};
    case '*': return {Kind::Star, 1};
    case '/': return {Kind::Slash, 1};
    case '=': return {Kind::Eq, 1};
    case '(': return {Kind::LParen, 1};
    case ')': return {Kind::RParen, 1};
    case ',': return {Kind::Comma, 1};
    case ';': return {Kind::Semicolon, 1};
    case '<':
      if (lookahead == '=') return {Kind::Le, 2};
      if (lookahead == '>') return {Kind::Ne, 2};
      return {Kind::Lt, 1};
    case '>': return lookahead == '=' ? SymbolMatch{Kind::Ge, 2} : SymbolMatch{Kind::Gt, 1};
    case ':': return lookahead == '=' ? SymbolMatch{Kind::Assign, 2} : SymbolMatch{};
    default: return {};
  }
}

constexpr std::array kKeywords = {
    std::pair{"program", Kind::KwProgram}, std::pair{"const", Kind::KwConst},
    std::pair{"var", Kind::KwVar},         std::pair{"procedure", Kind::KwProcedure},
    std::pair{"begin", Kind::KwBegin},     std::pair{"end", Kind::KwEnd},
    std::pair{"if", Kind::KwIf},           std::pair{"then", Kind::KwThen},
    std::pair{"else", Kind::KwElse},       std::pair{"while", Kind::KwWhile},
    std::pair{"do", Kind::KwDo},           std::pair{"call", Kind::KwCall},
    std::pair{"read", Kind::KwRead},       std::pair{"write", Kind::KwWrite},
    std::pair{"odd", Kind::KwOdd},
};

}  // namespace

std::optional<TokenKind> keyword_kind(std::string_view word) noexcept {
  for (const auto& [spelling, kind] : kKeywords) {
    if (word == spelling) return kind;
  }
  return std::nullopt;
}

Lexer::Lexer(std::string_view source, NameTable& names, DiagSink& diagnostics, std::uint32_t file)
    : source_(source), names_(names), diagnostics_(diagnostics), file_(file) {
  // 末列或末行可能比字节数多 1。
  if (source.size() >= std::numeric_limits<std::uint32_t>::max()) {
    throw std::length_error("源文件超出位置编码容量");
  }
}

// 课件第 3 章 S10–S13 的扫描总控。输入当前游标，输出下一合法单词或 EOF。
// 初态按首字节选择标识符、整数或符号分支，遇到坏输入上报后重新进入初态。
Token Lexer::next() {
  for (;;) {
    skip_whitespace();
    const auto begin = position_;
    if (at_end()) return make_token(Kind::Eof, begin);

    const char first = peek();
    if (is_letter(first)) return scan_word();
    if (is_digit(first)) return scan_integer();

    const auto symbol = match_symbol(first, peek(1));
    if (symbol.bytes != 0) {
      advance(symbol.bytes);
      return make_token(symbol.kind, begin);
    }
    if (first == ':') {
      advance();
      report(diag_code::kIncompleteAssign, begin, "孤立的冒号，赋值符号应写成 :=");
    } else {
      skip_invalid();
    }
  }
}

char Lexer::peek(std::size_t ahead) const noexcept {
  return ahead < source_.size() - position_.offset ? source_[position_.offset + ahead] : '\0';
}

void Lexer::advance(std::uint32_t bytes) noexcept {
  position_.offset += bytes;
  position_.col += bytes;
}

// 课件第 3 章 S10–S13 的扫描预处理。输入当前位置，输出跳过空白后的游标。
// CRLF 合并为一次换行；单独的 CR 与 LF 各换一行，Tab 按一个字节列前进。
void Lexer::skip_whitespace() noexcept {
  while (is_whitespace(peek())) {
    const char ch = peek();
    if (ch == '\r' || ch == '\n') {
      position_.offset += ch == '\r' && peek(1) == '\n' ? 2U : 1U;
      ++position_.line;
      position_.col = 1;
    } else {
      advance();
    }
  }
}

// 课件第 3 章 S10–S13 的扫描错误分支。输入第一个非法字节，输出整段 E1001。
// 遇到可重启的首字节停下，冒号留给初态区分赋值符和 E1002。
void Lexer::skip_invalid() {
  const auto begin = position_;
  do {
    advance();
    if (at_end()) break;
    const char ch = peek();
    if (is_whitespace(ch) || is_letter(ch) || is_digit(ch) || ch == ':' ||
        match_symbol(ch, peek(1)).bytes != 0) {
      break;
    }
  } while (true);
  report(diag_code::kInvalidCharacter, begin, "源码含非法字符");
}

// 课件第 3 章 S10–S13 的标识符状态。输入首字母位置，输出关键字或 Ident。
// 在字母数字自环上取最长单词，再按词面查关键字或驻留名字。
Token Lexer::scan_word() {
  const auto begin = position_;
  do {
    advance();
  } while (is_letter(peek()) || is_digit(peek()));

  const auto word = source_.substr(begin.offset, position_.offset - begin.offset);
  if (const auto kind = keyword_kind(word)) return make_token(*kind, begin);
  return make_token(Kind::Ident, begin, names_.intern(word));
}

// 课件第 3 章 S10–S13 的整数状态。输入首数字位置，输出完整的 Integer。
// 消费数字自环后按有符号 32 位范围转换，越界时保留单词并把属性置零。
Token Lexer::scan_integer() {
  const auto begin = position_;
  do {
    advance();
  } while (is_digit(peek()));

  std::int32_t value = 0;
  const auto parsed =
      std::from_chars(source_.data() + begin.offset, source_.data() + position_.offset, value);
  if (parsed.ec == std::errc::result_out_of_range) {
    report(diag_code::kIntegerOutOfRange, begin, "十进制整数字面量超过 2147483647");
    value = 0;
  }
  return make_token(Kind::Integer, begin, value);
}

Token Lexer::make_token(TokenKind kind, SourcePos begin, std::int64_t value) const {
  const auto spelling = source_.substr(begin.offset, position_.offset - begin.offset);
  return {kind, std::string{spelling}, value, {file_, begin, position_}};
}

void Lexer::report(DiagCode code, SourcePos begin, const char* message) {
  Diag diag;
  diag.code = code;
  diag.range = {file_, begin, position_};
  diag.message = message;
  diagnostics_.report(std::move(diag));
}

}  // namespace pl0
