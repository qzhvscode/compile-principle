// src/parse/ll1_parser.cpp —— 表驱动 LL(1) 分析器（引擎②）的实现。
//
// 【与引擎①的根本区别】
//   引擎①（递归下降）按文法手写「一个非终结符一个函数」，候选式的选择是
//   手写的 `if (lookahead == 'if') …`。引擎②把同样的展开过程交给**预测分析表**：
//   每个非终结符选哪个候选式，完全由 `M[A][a]` 查表决定，用**统一的显式栈**推进。
//   两份实现互相独立，事件流相同才能证明「事件流是语法树的函数」。
//
// 【分析循环（教材第 4 章）】
//   栈顶是一个「未完成的非终结符框架」，记着它是哪个非终结符、预测表选了哪个
//   候选式、右部处理到第几个符号、以及进入时消费了多少单词（Exit 锚点要用）。
//   每一步：
//     · 右部下一个是终结符   → 必须等于当前超前词，否则报错，消费它；
//     · 右部下一个是非终结符 → 查预测表选候选式，压一个新框架；
//     · 右部下一个是动作符号 → 发 Action，不消费输入；
//     · 右部处理完             → 发 Exit，回到上一层。
//
// 【事件锚点（契约 §4，与引擎①逐条一致）】
//   Enter   锚在超前词起点（零宽）
//   Exit    锚在本规则最后一个真实单词的终点；未消费单词时锚在 Enter 的锚点
//   Action  锚在上一真实单词的终点（零宽）
//   Token   区间就是单词自身区间
//   Error   在诊断上报之后发出（契约 §4）
//
// 【出错后怎么收场】
//   报错即停，不再消费输入、不再展开新规则；把栈上已经进入的框架按逆序退出
//   （最后进入的先退出），所以事件流里 Error 之后只剩 Exit，与引擎①一致。
//   这样两个引擎对同一个错误输入，在「同一位置」报「同一条诊断」，之后的事件
//   序列也逐条相同 —— 这就是对拍契约第 2 条的要求。

#include "ll1_parser.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "pl0/diag.hpp"
#include "pl0/event.hpp"
#include "pl0/token.hpp"

namespace pl0::parse {
namespace {

using K = TokenKind;

/// 一个未完成的非终结符框架。
struct Frame {
  std::uint16_t nonterm = 0;
  const grammar::Production* production = nullptr;
  std::size_t cursor = 0;
  SourceRange entry{};     ///< Enter 的锚点（本规则进入时的超前词起点）
  std::size_t before = 0;  ///< 进入时已消费的单词数
};

}  // namespace

LL1Parser::LL1Parser(std::vector<Token>* scanned, std::string grammarPath)
    : scanned_(scanned) {
  std::string error;
  const bool loaded = grammarPath.empty()
      ? grammar::Grammar::load_text(grammar::embedded_pl0_grammar(), grammar_, error)
      : grammar::Grammar::load(grammarPath, grammar_, error);
  if (!loaded) {
    error_ = error;
    return;
  }
  grammar::LL1Table::build(grammar_, table_);
  ready_ = true;
}

void LL1Parser::parse(TokenStream& stream, EventSink& sink, DiagSink& diags) {
  if (!ready_) {
    Diag diag;
    diag.code = diag_code::kUnexpectedToken;
    diag.message = error_;
    diags.report(std::move(diag));
    return;
  }

  std::optional<Token> lookahead;
  auto look = [&]() -> const Token& {
    if (!lookahead) {
      lookahead = stream.next();
      if (scanned_) scanned_->push_back(*lookahead);
    }
    return *lookahead;
  };

  SourceRange last{};        ///< 最后一个已消费单词的终点（零宽）
  std::size_t consumed = 0;  ///< 已发出的 Token 事件数
  bool failed = false;

  auto fail = [&](DiagCode code, std::string_view expected) {
    const Token& token = look();
    Diag diag;
    diag.code = code;
    diag.range = token.range;
    diag.message = "期待 " + std::string(expected) + "，读到 " + std::string(token_kind_name(token.kind));
    diags.report(std::move(diag));
    sink.on_event({EventKind::Error, code, nullptr, token.range});
    failed = true;
  };

  // 查表：返回候选式下标，-1 表示这一格不可用。
  // 查不到时若该非终结符可空，就退回空产生式继续——把错误「挂起」，
  // 让它在更具体的终结符不匹配处报出。这与递归下降（可选符号天然跳过、
  // 错误延迟到真正 match 的终结符）行为一致，保证首条诊断编号相同。
  auto select = [&](std::uint16_t nonterm) -> int {
    const int r = table_.entry(nonterm, look().kind);
    if (r >= 0) return r;
    if (grammar_.nullable(nonterm)) {
      for (const grammar::Production& p : grammar_.productions()) {
        if (p.lhs == nonterm && p.rhs.empty()) return static_cast<int>(p.index);
      }
    }
    return -1;
  };

  // Enter 锚在超前词起点（零宽）。返回锚点供 Exit 复用。
  auto enter = [&](std::uint16_t nonterm) -> SourceRange {
    const Token& token = look();
    const SourceRange anchor{token.range.file, token.range.begin, token.range.begin};
    sink.on_event({EventKind::Enter, nonterm, nullptr, anchor});
    return anchor;
  };

  // Exit 锚在本规则最后一个真实单词的终点；未消费单词时锚在 Enter 的锚点。
  auto leave = [&](std::uint16_t nonterm, std::size_t before, const SourceRange& entry) {
    const SourceRange anchor = consumed == before ? entry : last;
    sink.on_event({EventKind::Exit, nonterm, nullptr, anchor});
  };

  // 栈上待完成的框架。
  std::vector<Frame> stack;

  // 起始符框架。
  {
    const SourceRange root_entry = enter(grammar_.start());
    const int chosen = select(grammar_.start());
    if (chosen < 0) {
      fail(grammar::expected_nonterm_code(grammar_.start()),
           nonterm_name(static_cast<NontermId>(grammar_.start())));
      leave(grammar_.start(), consumed, root_entry);
    } else {
      Frame frame;
      frame.nonterm = grammar_.start();
      frame.production = &grammar_.productions()[static_cast<std::size_t>(chosen)];
      frame.entry = root_entry;
      frame.before = consumed;
      stack.push_back(std::move(frame));
    }
  }

  while (!failed && !stack.empty()) {
    Frame& frame = stack.back();
    if (frame.cursor >= frame.production->rhs.size()) {
      // 这个非终结符处理完了：发 Exit，回到上一层，并让父框架推进到下一个符号。
      leave(frame.nonterm, frame.before, frame.entry);
      stack.pop_back();
      if (!stack.empty()) ++stack.back().cursor;
      continue;
    }

    const grammar::Symbol& symbol = frame.production->rhs[frame.cursor];
    if (symbol.kind == grammar::Symbol::Kind::Terminal) {
      const auto expected = static_cast<K>(symbol.id);
      if (look().kind != expected) {
        fail(grammar::expected_token_code(expected), std::string(token_kind_name(expected)));
        break;
      }
      const Token token = *lookahead;
      sink.on_event({EventKind::Token, 0, &token, token.range, token.prov});
      last = SourceRange{token.range.file, token.range.end, token.range.end};
      ++consumed;
      ++frame.cursor;
      lookahead.reset();
      continue;
    }

    if (symbol.kind == grammar::Symbol::Kind::Action) {
      // 动作名 → ActionId。找不到发 0（不会发生，文法已校验）。
      std::uint16_t id = 0;
      for (std::uint16_t a = 1; a < static_cast<std::uint16_t>(ActionId::Count_); ++a) {
        if (action_name(static_cast<ActionId>(a)) == "@" + symbol.text) { id = a; break; }
      }
      sink.on_event({EventKind::Action, id, nullptr, last});
      ++frame.cursor;
      continue;
    }

    // 非终结符：先 Enter（与引擎①一致，报错前已经进入），再查预测表选候选式。
    const SourceRange child_entry = enter(symbol.id);
    const int chosen = select(symbol.id);
    if (chosen < 0) {
      // 查不到候选式：报错后立即退出这个非终结符（它与引擎①里「进入→报错→退出」一致）。
      fail(grammar::expected_nonterm_code(symbol.id),
           nonterm_name(static_cast<NontermId>(symbol.id)));
      leave(symbol.id, consumed, child_entry);
      break;
    }
    Frame child;
    child.nonterm = symbol.id;
    child.production = &grammar_.productions()[static_cast<std::size_t>(chosen)];
    child.entry = child_entry;
    child.before = consumed;
    stack.push_back(std::move(child));
  }

  // 出错后：把栈上已经进入的框架按逆序退出（最后进入的先退出）。
  while (!stack.empty()) {
    Frame& frame = stack.back();
    leave(frame.nonterm, frame.before, frame.entry);
    stack.pop_back();
  }
}

}  // namespace pl0::parse
