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
#include "ll1_parser.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "pl0/diag.hpp"
#include "pl0/event.hpp"
#include "pl0/token.hpp"
#include "tree.hpp"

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

const grammar::Production* predict(const grammar::Grammar& grammar, const grammar::LL1Table& table,
                                   std::uint16_t nonterm, K lookahead) {
  const int choice = table.entry(nonterm, lookahead);
  if (choice >= 0) return &grammar.productions()[static_cast<std::size_t>(choice)];

  // 无匹配项时先展开必选的单候选规则，或跳过可选规则。
  // 普通条件在 RD 中先进入表达式，只有 odd 才选择另一候选式。
  const grammar::Production* only = nullptr;
  std::size_t count = 0;
  for (const auto& production : grammar.productions()) {
    if (production.lhs != nonterm) continue;
    if (production.rhs.empty() || nonterm == static_cast<std::uint16_t>(NontermId::Condition)) {
      return &production;
    }
    only = &production;
    ++count;
  }
  return count == 1 ? only : nullptr;
}

}  // namespace

std::optional<grammar::SyntaxExpectation> predictive_expectation(
    const grammar::Grammar& grammar, const grammar::LL1Table& table,
    std::span<const Token> prefix) {
  std::vector<grammar::Symbol> pending{{grammar::Symbol::Kind::Nonterminal, {}, grammar.start()}};
  std::size_t cursor = 0;
  while (!pending.empty() && cursor < prefix.size()) {
    const auto symbol = std::move(pending.back());
    pending.pop_back();
    const K kind = prefix[cursor].kind;
    switch (symbol.kind) {
      case grammar::Symbol::Kind::Action:
        break;
      case grammar::Symbol::Kind::Terminal:
        if (kind != static_cast<K>(symbol.id)) return grammar::expect_terminal(static_cast<K>(symbol.id));
        ++cursor;
        break;
      case grammar::Symbol::Kind::Nonterminal: {
        const auto* production = predict(grammar, table, symbol.id, kind);
        if (!production) return grammar::expect_rule(grammar, static_cast<NontermId>(symbol.id));
        pending.insert(pending.end(), production->rhs.rbegin(), production->rhs.rend());
        break;
      }
    }
  }
  return std::nullopt;
}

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

  analyze_predictive(stream, sink, diags, grammar_, table_, scanned_);
}

void analyze_predictive(TokenStream& stream, EventSink& sink, DiagSink& diags,
                        const grammar::Grammar& grammar, const grammar::LL1Table& table,
                        std::vector<Token>* scanned, const grammar::SyntaxExpectation* first,
                        std::optional<SourceRange> announced) {
  using N = NontermId;
  using SymbolKind = grammar::Symbol::Kind;
  const auto rule = [](const Frame& frame) { return static_cast<N>(frame.nonterm); };
  grammar::SyntaxErrors errors(sink, diags, announced);
  std::optional<Token> lookahead;
  auto look = [&]() -> const Token& {
    if (!lookahead) {
      lookahead = stream.next();
      if (scanned) scanned->push_back(*lookahead);
    }
    return *lookahead;
  };
  SourceRange last{};
  std::size_t consumed = 0;
  std::vector<Frame> stack;
  auto enter = [&](std::uint16_t id, const grammar::Production* production) {
    const auto& range = look().range;
    const SourceRange anchor{range.file, range.begin, range.begin};
    sink.on_event({EventKind::Enter, id, nullptr, anchor});
    stack.push_back({id, production, 0, anchor, consumed});
  };
  auto pop = [&] {
    const auto& top = stack.back();
    sink.on_event({EventKind::Exit, top.nonterm, nullptr,
                   top.before == consumed ? top.entry : last});
    stack.pop_back();
  };
  auto report = [&](const grammar::SyntaxExpectation& expected) {
    errors.report(first ? *first : expected, look());
    first = nullptr;
  };
  // 保留语句的外围 Body/StatementTail。缺项所在的语句及其内层框架先配对退出。
  auto recover = [&] {
    while (stack.size() >= 2) {
      const N parent = rule(stack[stack.size() - 2]);
      if (rule(stack.back()) == N::Condition &&
          (look().kind == K::KwThen || look().kind == K::KwDo)) {
        const auto& parent_frame = stack[stack.size() - 2];
        const auto& rhs = parent_frame.production->rhs;
        if (parent_frame.cursor + 2 < rhs.size() &&
            rhs[parent_frame.cursor + 1].kind == SymbolKind::Terminal &&
            rhs[parent_frame.cursor + 1].id == static_cast<std::uint16_t>(look().kind) &&
            rhs[parent_frame.cursor + 2].kind == SymbolKind::Action) {
          pop();
          ++stack.back().cursor;
          return true;
        }
      }
      if (rule(stack.back()) == N::Statement && (parent == N::Body || parent == N::StatementTail)) {
        pop();
        ++stack.back().cursor;
        while (!grammar::statement_sync(grammar, look().kind)) lookahead.reset();
        return true;
      }
      pop();
    }
    return false;
  };

  enter(grammar.start(), predict(grammar, table, grammar.start(), look().kind));
  bool recovering = false;
  while (!stack.empty()) {
    auto& top = stack.back();
    if (!top.production) {
      report(grammar::expect_rule(grammar, rule(top)));
      recovering = recover();
      if (!recovering) break;
      continue;
    }
    if (top.cursor == top.production->rhs.size()) {
      pop();
      if (!stack.empty()) ++stack.back().cursor;
      continue;
    }
    const auto& symbol = top.production->rhs[top.cursor];
    switch (symbol.kind) {
      case SymbolKind::Nonterminal: {
        const bool resume = recovering && static_cast<N>(symbol.id) == N::StatementTail &&
                            grammar::starts_statement(grammar, look().kind);
        const auto* production = predict(grammar, table, symbol.id,
                                         resume ? K::Semicolon : look().kind);
        enter(symbol.id, production);
        if (resume && production) {
          report(grammar::expect_terminal(K::Semicolon));
          ++stack.back().cursor;
        }
        recovering = false;
        break;
      }
      case SymbolKind::Terminal: {
        const auto expected = static_cast<K>(symbol.id);
        if (look().kind != expected) {
          report(grammar::expect_terminal(expected));
          if ((expected == K::KwThen || expected == K::KwDo) &&
              grammar::starts_statement(grammar, look().kind) &&
              top.cursor + 1 < top.production->rhs.size() &&
              top.production->rhs[top.cursor + 1].kind == SymbolKind::Action) {
            top.cursor += 2;  // 跳过缺失的关键字与依赖它的翻译动作。
            break;
          }
          recovering = recover();
          if (!recovering) {
            while (!stack.empty()) pop();
          }
          break;
        }
        const Token token = *lookahead;
        sink.on_event({EventKind::Token, 0, &token, token.range, token.prov});
        last = {token.range.file, token.range.end, token.range.end};
        ++consumed;
        ++top.cursor;
        if (recovering && (expected == K::KwThen || expected == K::KwDo)) ++top.cursor;
        recovering = false;
        lookahead.reset();
        break;
      }
      case SymbolKind::Action:
        sink.on_event({EventKind::Action, action_id_of(symbol.text), nullptr, last});
        ++top.cursor;
        break;
    }
  }
  while (!stack.empty()) pop();
}

}  // namespace pl0::parse
