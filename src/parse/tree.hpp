#pragma once

// src/parse/tree.hpp —— 语法树与事件流重放。
//
// 【为什么要有这一层】
//   四个引擎（递归下降 / 表驱动 LL(1) / SLR(1) / 算符优先）分析算法各不相同，
//   但**事件流是语法树的函数**：同一棵语法树必然重放出同一条事件序列。
//   所以表驱动与自底向上的两个引擎（SLR、算符优先）先建树，再按规范先序重放，
//   就能保证四引擎逐条相同 —— 这就是对拍（独创点①）能成立的前提。
//
// 【重放的锚点规则（契约 §4）】
//   Enter   锚在**超前词起点**（零宽）：重放时「下一个要发出的 Token 事件」的起点。
//   Exit    锚在本规则**最后一个真实单词的终点**；本规则没消费单词时锚在 Enter 的锚点。
//   Action  锚在**上一真实单词的终点**（零宽）。
//   Token   区间就是单词自己的区间。

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../grammar/syntax_error.hpp"
#include "pl0/event.hpp"
#include "pl0/token.hpp"

namespace pl0::parse {

struct SyntaxRecovery {
  Token actual;
  grammar::SyntaxExpectation expected;
};

/// LR 恢复用错误节点记录超前词，锚点则保留被丢弃的语句起点。
struct TreeNode {
  enum class Kind : std::uint8_t { Terminal, Nonterminal, Action, Error };

  Kind kind = Kind::Terminal;
  Token token;            ///< Terminal：单词本身
  std::uint16_t nonterm = 0;  ///< Nonterminal：NontermId
  std::string action;         ///< Action：动作名（不含 @）
  std::vector<TreeNode> children;
  std::shared_ptr<const SyntaxRecovery> recovery;
};

/// 把语法树重放成规范事件序列。
class EventReplayer {
 public:
  EventReplayer(EventSink& sink, grammar::SyntaxErrors& errors) : sink_(sink), errors_(errors) {}

  /// 重放整棵树。root 必须是 Prog。
  void replay(const TreeNode& root);

  /// 设置「边界超前词」：当重放的子树末尾有空的 ε 节点（如空 MulTail/AddTail），
  /// 其 Enter 锚点应锚在「子树之外的下一个词」的起点。整棵树重放（引擎③）时
  /// 树内总有下一个词，不需要它；子树重放（引擎④表达式）时用它补上树外超前词。
  void set_boundary(const Token& token) { boundary_ = token; }

 private:
  void collect_tokens(const TreeNode& node);
  bool replay_node(const TreeNode& node);
  /// 超前词起点：下一个要发出的 Token 事件的起点。
  SourceRange lookahead_anchor() const;

  EventSink& sink_;
  grammar::SyntaxErrors& errors_;
  std::vector<Token> tokens_;   ///< 先序收集到的全部单词
  std::size_t token_index_ = 0;
  SourceRange last_{};          ///< 上一真实单词的终点（零宽）
  std::size_t consumed_ = 0;    ///< 已发出的 Token 事件数
  std::optional<Token> boundary_;  ///< 树外超前词（子树重放时用）
};

/// 动作名 → ActionId。找不到返回 0。
std::uint16_t action_id_of(const std::string& name) noexcept;

}  // namespace pl0::parse
