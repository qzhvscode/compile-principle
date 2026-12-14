// src/lex/dfa_lexer.cpp —— 用生成的 DFA 表扫描源码。

#include "dfa_lexer.hpp"

#include <charconv>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#include "lexer.hpp"

namespace pl0 {
namespace {

bool is_whitespace(char ch) noexcept {
  return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

}  // namespace

DfaLexer::DfaLexer(const lex::Dfa& dfa, std::string_view source, NameTable& names,
                   DiagSink& diagnostics, std::uint32_t file)
    : dfa_(&dfa), source_(source), names_(names), diagnostics_(diagnostics), file_(file) {
  if (source.size() >= std::numeric_limits<std::uint32_t>::max()) {
    throw std::length_error("源文件超出位置编码容量");
  }
}

Token DfaLexer::next() {
  for (;;) {
    skip_whitespace();
    const auto begin = position_;
    if (at_end()) return make_token(TokenKind::Eof, begin);

    // ---- 表驱动识别：从初态按字节推进，记住最后一次到达终态的位置 ----
    int state = dfa_->start;
    std::size_t cursor = position_.offset;
    std::size_t best_end = position_.offset;
    int best_state = -1;
    while (cursor < source_.size()) {
      const int next_state = dfa_->step(state, static_cast<unsigned char>(source_[cursor]));
      if (next_state < 0 || dfa_->is_sink(next_state)) break;
      state = next_state;
      ++cursor;
      if (dfa_->accept_of(state) != 0) {
        best_state = state;
        best_end = cursor;
      }
    }

    if (best_state < 0) {
      // 首字节就不认识。孤立冒号单独报 E1002，其余连续非法字节合并报 E1001。
      if (peek() == ':') {
        advance();
        report(diag_code::kIncompleteAssign, begin, "孤立的冒号，赋值符号应写成 :=");
        continue;
      }
      skip_invalid();
      continue;
    }

    // 最长匹配：只前进到 best_end（多余字节留给下一个单词重新识别）。
    advance(static_cast<std::uint32_t>(best_end - position_.offset));

    const int label = lex::first_label(dfa_->accept_of(best_state));
    switch (label) {
      case lex::kLabelWord: {
        const auto word = source_.substr(begin.offset, position_.offset - begin.offset);
        if (const auto kind = keyword_kind(word)) return make_token(*kind, begin);
        return make_token(TokenKind::Ident, begin, names_.intern(word));
      }
      case lex::kLabelNumber: {
        std::int32_t value = 0;
        const auto parsed = std::from_chars(source_.data() + begin.offset,
                                            source_.data() + position_.offset, value);
        if (parsed.ec == std::errc::result_out_of_range) {
          report(diag_code::kIntegerOutOfRange, begin, "十进制整数字面量超过 2147483647");
          value = 0;
        }
        return make_token(TokenKind::Integer, begin, value);
      }
      default: {
        const int kind = label - lex::kLabelKindBase;
        if (kind < 0 || kind >= static_cast<int>(TokenKind::Count_)) {
          report(diag_code::kInvalidCharacter, begin, "源码含非法字符");
          continue;
        }
        return make_token(static_cast<TokenKind>(kind), begin);
      }
    }
  }
}

char DfaLexer::peek(std::size_t ahead) const noexcept {
  return ahead < source_.size() - position_.offset ? source_[position_.offset + ahead] : '\0';
}

void DfaLexer::advance(std::uint32_t bytes) noexcept {
  position_.offset += bytes;
  position_.col += bytes;
}

// 与手写词法器同一套空白规则：CRLF 算一次换行，Tab 按一个字节的列前进。
void DfaLexer::skip_whitespace() noexcept {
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

// 连续非法字节合并成一条 E1001。停止条件也用表判断：从初态能走通的字节
// 一定是下一个单词的开头（与手写版「遇到可重启首字节停下」等价）。
void DfaLexer::skip_invalid() {
  const auto begin = position_;
  do {
    advance();
    if (at_end()) break;
    const char ch = peek();
    if (is_whitespace(ch)) break;
    if (!dfa_->is_sink(dfa_->step(dfa_->start, static_cast<unsigned char>(ch)))) break;
  } while (true);
  report(diag_code::kInvalidCharacter, begin, "源码含非法字符");
}

Token DfaLexer::make_token(TokenKind kind, SourcePos begin, std::int64_t value) const {
  const auto spelling = source_.substr(begin.offset, position_.offset - begin.offset);
  return {kind, std::string{spelling}, value, {file_, begin, position_}};
}

void DfaLexer::report(DiagCode code, SourcePos begin, const char* message) {
  Diag diag;
  diag.code = code;
  diag.range = {file_, begin, position_};
  diag.message = message;
  diagnostics_.report(std::move(diag));
}

}  // namespace pl0
