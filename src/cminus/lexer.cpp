#include "lexer.hpp"

#include <array>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <utility>

namespace pl0::cminus {
namespace {
using K = TokenKind;

bool letter(char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'); }
bool digit(char ch) { return ch >= '0' && ch <= '9'; }
bool space(char ch) { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'; }

constexpr std::array keywords{
    std::pair{"else", K::KwElse}, std::pair{"if", K::KwIf}, std::pair{"int", K::KwInt},
    std::pair{"return", K::KwReturn}, std::pair{"void", K::KwVoid}, std::pair{"while", K::KwWhile},
};

K single_symbol(char ch) {
  switch (ch) {
    case '+': return K::Plus;
    case '-': return K::Minus;
    case '*': return K::Star;
    case ';': return K::Semicolon;
    case ',': return K::Comma;
    case '(': return K::LParen;
    case ')': return K::RParen;
    case '[': return K::LBracket;
    case ']': return K::RBracket;
    case '{': return K::LBrace;
    case '}': return K::RBrace;
    default: return K::Error;
  }
}
}  // namespace

CMinusLexer::CMinusLexer(std::string_view source, NameTable& names, DiagSink& diagnostics,
                         std::uint32_t file)
    : source_(source), names_(names), diagnostics_(diagnostics), file_(file) {
  if (source.size() >= std::numeric_limits<std::uint32_t>::max()) {
    throw std::length_error("源文件超出位置编码容量");
  }
}

char CMinusLexer::peek() const noexcept {
  return ended() ? '\0' : source_[position_.offset];
}

char CMinusLexer::consume() noexcept {
  const char ch = source_[position_.offset++];
  if (ch == '\r' || (ch == '\n' &&
                    (position_.offset == 1 || source_[position_.offset - 2] != '\r'))) {
    ++position_.line;
    position_.col = 1;
  } else if (ch != '\n') {
    ++position_.col;
  }
  return ch;
}

Token CMinusLexer::token(K kind, SourcePos begin, std::int64_t value) const {
  return {kind, std::string(source_.substr(begin.offset, position_.offset - begin.offset)),
          value, {file_, begin, position_}};
}

void CMinusLexer::diagnose(DiagCode code, SourcePos begin, SourcePos end, std::string_view message) {
  Diag diag;
  diag.code = code;
  diag.range = {file_, begin, end};
  diag.message = message;
  diagnostics_.report(std::move(diag));
}

Token CMinusLexer::next() {
  auto state = State::Start;
  SourcePos begin;
  SourcePos comment_open_end;
  for (;;) {
    switch (state) {
      case State::Start: {
        while (space(peek())) consume();
        begin = position_;
        if (ended()) return token(K::Eof, begin);
        const char ch = consume();
        if (letter(ch)) {
          state = State::Identifier;
        } else if (digit(ch)) {
          state = State::Integer;
        } else if (ch == '/') {
          state = State::Slash;
        } else {
          // 关系及赋值符号先尝试双字节终态。单独 ! 不是单词。
          if (peek() == '=') {
            K kind = K::Error;
            switch (ch) {
              case '=': kind = K::Eq; break;
              case '!': kind = K::Ne; break;
              case '<': kind = K::Le; break;
              case '>': kind = K::Ge; break;
              default: break;
            }
            if (kind != K::Error) {
              consume();
              return token(kind, begin);
            }
          }
          if (ch == '=') return token(K::Assign, begin);
          if (ch == '<') return token(K::Lt, begin);
          if (ch == '>') return token(K::Gt, begin);
          const auto kind = single_symbol(ch);
          if (kind != K::Error) return token(kind, begin);
          diagnose(diag_code::kInvalidCharacter, begin, position_, "非法字符");
        }
        break;
      }
      case State::Identifier: {
        while (letter(peek())) consume();
        auto word = token(K::Ident, begin);
        for (const auto& [name, kind] : keywords) {
          if (word.lexeme == name) {
            word.kind = kind;
            return word;
          }
        }
        word.value = names_.intern(word.lexeme);
        return word;
      }
      case State::Integer: {
        while (digit(peek())) consume();
        auto number = token(K::Integer, begin);
        std::int32_t value = 0;
        const auto parsed = std::from_chars(number.lexeme.data(),
                                            number.lexeme.data() + number.lexeme.size(), value);
        if (parsed.ec == std::errc::result_out_of_range) {
          diagnose(diag_code::kIntegerOutOfRange, begin, position_, "整数字面量超出 32 位范围");
        } else {
          number.value = value;
        }
        return number;
      }
      case State::Slash:
        if (peek() != '*') return token(K::Slash, begin);
        consume();
        comment_open_end = position_;
        state = State::Comment;
        break;
      case State::Comment:
      case State::CommentStar: {
        if (ended()) {
          diagnose(diag_code::kUnterminatedComment, begin, comment_open_end, "注释缺少 */");
          return token(K::Eof, position_);
        }
        const char ch = consume();
        if (state == State::CommentStar && ch == '/') {
          state = State::Start;
        } else {
          state = ch == '*' ? State::CommentStar : State::Comment;
        }
        break;
      }
    }
  }
}

}  // namespace pl0::cminus
