#pragma once

// src/lex/dfa_lexer.hpp —— 表驱动词法器：识别动作全部由 DFA 表决定。
//
// 与手写 Lexer（lexer.cpp）的关系：
//   · 相同的对外接口（next() 返回 Token）、相同的空白/行列号规则、
//     相同的错误恢复策略与属性值处理；
//   · 唯一区别是「怎么认出一个单词」——手写版把状态转移写成 switch/if，
//     这里每个字节都去查 automatontable（Dfa::step），最长匹配靠「记住最后一次
//     到达终态的位置」实现。
// 两者对同一份源码的 Token 序列必须逐条相同（tests/unit/test_dfa_lexer.cpp）。

#include <cstdint>
#include <string_view>

#include "automaton.hpp"
#include "name_table.hpp"
#include "pl0/diag.hpp"
#include "pl0/token.hpp"

namespace pl0 {

class DfaLexer {
 public:
  DfaLexer(const lex::Dfa& dfa, std::string_view source, NameTable& names, DiagSink& diagnostics,
           std::uint32_t file = 0);

  /// 消费到下一个单词；与本文件同名的零宽 EOF 可重复返回。
  Token next();

 private:
  char peek(std::size_t ahead = 0) const noexcept;
  bool at_end() const noexcept { return position_.offset == source_.size(); }
  void advance(std::uint32_t bytes = 1) noexcept;
  void skip_whitespace() noexcept;
  void skip_invalid();
  Token make_token(TokenKind kind, SourcePos begin, std::int64_t value = 0) const;
  void report(DiagCode code, SourcePos begin, const char* message);

  const lex::Dfa* dfa_;
  std::string_view source_;
  NameTable& names_;
  DiagSink& diagnostics_;
  std::uint32_t file_;
  SourcePos position_{};
};

}  // namespace pl0
