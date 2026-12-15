// 单词（种别码 + 属性值）。负责人 A。
// 契约状态：草案（docs/contracts.md §2）
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "pl0/prov.hpp"
#include "pl0/source.hpp"

namespace pl0 {

/// 种别码。数值即报告中“种别码表”的编码，定稿后不得改动顺序。
enum class TokenKind : std::uint8_t {
  // 特殊
  Eof = 0,
  Error,
  // 标识符与常数
  Ident,
  Integer,
  // 关键字（大纲严格模式）
  KwProgram,
  KwConst,
  KwVar,
  KwProcedure,
  KwBegin,
  KwEnd,
  KwIf,
  KwThen,
  KwElse,
  KwWhile,
  KwDo,
  KwCall,
  KwRead,
  KwWrite,
  KwOdd,
  // 运算符
  Plus,       // +
  Minus,      // -
  Star,       // *
  Slash,      // /
  Eq,         // =
  Ne,         // <>
  Lt,         // <
  Le,         // <=
  Gt,         // >
  Ge,         // >=
  Assign,     // :=
  // 界符
  LParen,     // (
  RParen,     // )
  Comma,      // ,
  Semicolon,  // ;
  // 兼容模式 / 扩展模式另行追加在此之后（不得插入到上面）
  KwInt,
  KwVoid,
  KwReturn,
  LBracket,
  RBracket,
  LBrace,
  RBrace,
  Count_
};

/// 每次编译的词法名字表下标，0 也是有效名字编号。
using NameId = std::uint32_t;

struct Token {
  TokenKind kind = TokenKind::Eof;
  std::string lexeme;         ///< 原文
  std::int64_t value = 0;     ///< Integer 的值；Ident 时为名字表下标
  SourceRange range{};
  ProvId prov = kNoProv;
};

/// 种别名（用于 --dump=tokens 与报告），定义在 src/core/contracts.cpp。
std::string_view token_kind_name(TokenKind k) noexcept;

/// 种别码词面 → 种别码。文法工具（FIRST/FOLLOW/SELECT、分析表）按词面读文法，
/// 需要把词面还原成种别码才能和词法器对上。未知词面返回 std::nullopt。
/// 定义在 src/core/contracts.cpp。
std::optional<TokenKind> token_kind_from_name(std::string_view name) noexcept;

}  // namespace pl0
