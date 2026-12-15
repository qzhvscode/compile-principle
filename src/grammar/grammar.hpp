#pragma once

// src/grammar/grammar.hpp —— 文法文件解析与 FIRST/FOLLOW/SELECT 计算。
//
// 【读什么】
//   grammar/pl0.grammar 是全组唯一的事实来源。格式见 grammar/README.md：
//     - `#` 开头是注释；
//     - `%start Prog` 指定起始规则；
//     - `A -> B C | ε` 表示候选式，后续以 `|` 起头的行续接上一非终结符；
//     - 单引号里的词面是终结符，IDENT / INTEGER / EOF 是词法类别；
//     - 裸名称是非终结符（编号按左部首次出现的顺序从 1 起）；
//     - `@name` 是动作符号，不消费终结符。
//
// 【动作符号怎么处理】
//   计算 FIRST / FOLLOW 时，@name 视作 ε：它不消费输入，也不影响可空性。
//   但产生式里要保留它的位置 —— 事件流要按位置发动作（契约 §4）。

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "pl0/diag.hpp"
#include "pl0/event.hpp"
#include "pl0/token.hpp"

namespace pl0::grammar {

std::string_view embedded_pl0_grammar() noexcept;

/// 期待某个终结符时该报哪个语法错误编号。四个引擎共用一份，
/// 保证同一个缺失报同一个编号（错误编号是契约的一部分）。
DiagCode expected_token_code(TokenKind kind) noexcept;

/// 期待某个非终结符（表里查不到候选式）时该报哪个语法错误编号。
/// 与主线严格解析器 src/backend/strict_parser.cpp 保持一致。
DiagCode expected_nonterm_code(std::uint16_t nonterm) noexcept;

/// 文法符号的三种身份。
struct Symbol {
  enum class Kind : std::uint8_t { Terminal, Nonterminal, Action };

  Kind kind = Kind::Terminal;
  std::string text;      ///< 终结符词面 / 非终结符名 / 动作名（不含 @）
  std::uint16_t id = 0;  ///< 非终结符：NontermId；终结符：TokenKind 的数值
};

/// 一条候选式（产生式）。
struct Production {
  std::uint16_t lhs = 0;   ///< 左部非终结符的 NontermId
  std::string lhsName;
  std::vector<Symbol> rhs;
  /// 右部里的动作符号，按出现顺序。一条产生式可能有多个动作
  /// （例如 'if' 的 @if_then 与 @if_end），位置信息在 rhs 里。
  std::vector<std::string> actions;
  std::size_t line = 0;    ///< 文法文件里的行号，报错与报告用
  std::size_t index = 0;   ///< 在 productions() 里的下标
};

/// 终结符集合。位号就是 TokenKind 的数值，所以集合可以直接当位图用。
class TerminalSet {
 public:
  TerminalSet() = default;

  void insert(TokenKind kind);
  bool contains(TokenKind kind) const;
  bool empty() const { return words_.empty(); }
  /// 按种别码升序列出集合里的终结符。
  std::vector<TokenKind> list() const;
  /// 报告用的紧凑写法：{program, IDENT, ...}
  std::string to_string() const;

 private:
  std::map<std::uint16_t, std::string> words_;  ///< 种别码 → 词面
};

/// 解析好的文法与它的 FIRST / FOLLOW 集。
class Grammar {
 public:
  /// 读文法文件。成功返回 true；失败时 error 里写明原因与行号。
  static bool load_text(std::string_view text, Grammar& out, std::string& error);
  static bool load(const std::string& path, Grammar& out, std::string& error);

  const std::vector<Production>& productions() const { return productions_; }
  /// 非终结符名单，顺序即编号顺序（从 1 起）。
  const std::vector<std::string>& nonterminals() const { return nonterminals_; }
  std::uint16_t start() const { return start_; }
  /// 动作符号名单，顺序即它在文件里出现的顺序。
  const std::vector<std::string>& actions() const { return actions_; }

  /// FIRST(非终结符)
  const TerminalSet& first(std::uint16_t nonterm) const;
  /// FOLLOW(非终结符)
  const TerminalSet& follow(std::uint16_t nonterm) const;
  /// SELECT(产生式) = FIRST(右部) ∪（右部可空时加 FOLLOW(左部)）
  TerminalSet select(const Production& production) const;
  /// 非终结符是否可推出空串。
  bool nullable(std::uint16_t nonterm) const;
  /// 产生式的右部是否可推出空串。
  bool nullable_rhs(const Production& production) const;

  /// 文法里出现过的全部终结符（按种别码升序）。
  const std::vector<TokenKind>& terminals() const { return terminals_; }

 private:
  void compute_first_follow();
  TerminalSet first_of_sequence(const std::vector<Symbol>& symbols, bool* nullable) const;

  std::vector<Production> productions_;
  std::vector<std::string> nonterminals_;  ///< 下标 i 对应编号 i+1
  std::vector<std::string> actions_;
  std::vector<TokenKind> terminals_;
  std::uint16_t start_ = 0;

  std::map<std::uint16_t, TerminalSet> first_;
  std::map<std::uint16_t, TerminalSet> follow_;
  std::map<std::uint16_t, bool> nullable_;
};

}  // namespace pl0::grammar
