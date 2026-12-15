// src/parse/tree.cpp —— 语法树的事件流重放。
//
// 重放的顺序就是产生式右部的顺序：
//   Enter 左部
//   逐个右部符号：终结符发 Token、非终结符递归、动作发 Action
//   Exit 左部
// 这与递归下降引擎「函数调用即 Enter、右部顺序处理、返回即 Exit」完全对应。

#include "tree.hpp"

#include <algorithm>

namespace pl0::parse {

std::uint16_t action_id_of(const std::string& name) noexcept {
  for (std::uint16_t id = 1; id < static_cast<std::uint16_t>(ActionId::Count_); ++id) {
    if (action_name(static_cast<ActionId>(id)) == "@" + name) return id;
  }
  return 0;
}

void EventReplayer::collect_tokens(const TreeNode& node) {
  if (node.kind == TreeNode::Kind::Terminal || node.kind == TreeNode::Kind::Error) {
    tokens_.push_back(node.token);
    return;
  }
  for (const TreeNode& child : node.children) collect_tokens(child);
}

SourceRange EventReplayer::lookahead_anchor() const {
  if (token_index_ < tokens_.size()) {
    const SourceRange& range = tokens_[token_index_].range;
    return SourceRange{range.file, range.begin, range.begin};
  }
  // 树内没有下一个词了：若有边界超前词（子树重放），锚在它的起点；
  // 否则锚在上一个真实单词的终点（整棵树重放时的 EOF 之后）。
  if (boundary_) {
    return SourceRange{boundary_->range.file, boundary_->range.begin, boundary_->range.begin};
  }
  return last_;
}

bool EventReplayer::replay_node(const TreeNode& node) {
  const std::size_t before = consumed_;
  const SourceRange entry = lookahead_anchor();
  sink_.on_event({EventKind::Enter, node.nonterm, nullptr, entry});

  bool damaged = false;
  for (const TreeNode& child : node.children) {
    switch (child.kind) {
      case TreeNode::Kind::Terminal:
        sink_.on_event({EventKind::Token, 0, &child.token, child.token.range, child.token.prov});
        last_ = SourceRange{child.token.range.file, child.token.range.end, child.token.range.end};
        ++consumed_;
        ++token_index_;
        break;
      case TreeNode::Kind::Action:
        if (!damaged) sink_.on_event({EventKind::Action, action_id_of(child.action), nullptr, last_});
        break;
      case TreeNode::Kind::Nonterminal:
        damaged = replay_node(child) || damaged;
        break;
      case TreeNode::Kind::Error:
        errors_.report(child.recovery->expected, child.recovery->actual);
        damaged = true;
        ++token_index_;
        break;
    }
  }

  const SourceRange anchor = consumed_ == before ? entry : last_;
  sink_.on_event({EventKind::Exit, node.nonterm, nullptr, anchor});
  return damaged;
}

void EventReplayer::replay(const TreeNode& root) {
  tokens_.clear();
  token_index_ = 0;
  consumed_ = 0;
  last_ = SourceRange{};
  collect_tokens(root);
  replay_node(root);
}

}  // namespace pl0::parse
