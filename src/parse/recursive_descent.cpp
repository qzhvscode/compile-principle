// src/parse/recursive_descent.cpp —— 递归下降分析器（引擎①）。
//
// 【文法】
//   严格按 grammar/pl0.grammar（主线唯一事实来源）实现，
//   动作位置与 produce 表逐条对应：
//     Prog      -> 'program' IDENT @program_begin ';' Block EOF @program_end
//     Block     -> ConstOpt VarOpt ProcOpt @block_ready Body
//     ConstOpt  -> 'const' ConstItem ConstTail | ε
//     ConstItem -> IDENT ':=' INTEGER @declare_const
//     ConstTail -> ',' ConstItem ConstTail | ε
//     VarOpt    -> 'var' VarItem VarTail | ε
//     VarItem   -> IDENT @declare_var
//     VarTail   -> ',' VarItem VarTail | ε
//     ProcOpt   -> ProcItem ProcTail | ε
//     ProcItem  -> 'procedure' IDENT @proc_begin '(' FormalOpt ')' ';' Block @proc_end
//     ProcTail  -> ';' ProcItem ProcTail | ε
//     FormalOpt -> FormalItem FormalTail | ε
//     FormalItem-> IDENT @declare_param
//     FormalTail-> ',' FormalItem FormalTail | ε
//     Body      -> 'begin' Statement StatementTail 'end'
//     StatementTail -> ';' Statement StatementTail | ε
//     Statement -> IDENT ':=' Exp @assign
//                | 'if' Condition 'then' @if_then Statement ElseOpt @if_end
//                | 'while' @while_head Condition 'do' @while_do Statement @while_end
//                | 'call' IDENT ActualOpt @call
//                | Body
//                | 'read' '(' ReadItem ReadTail ')'
//                | 'write' '(' WriteItem WriteTail ')'
//     ElseOpt   -> 'else' @if_else Statement | ε
//     ActualOpt -> '(' ActualItem ActualTail ')' | ε
//     ActualItem-> Exp @argument
//     ActualTail-> ',' ActualItem ActualTail | ε
//     ReadItem  -> IDENT @read
//     ReadTail  -> ',' ReadItem ReadTail | ε
//     WriteItem -> Exp @write
//     WriteTail -> ',' WriteItem WriteTail | ε
//     Condition -> Exp RelOp Exp @compare | 'odd' Exp @test_odd
//     RelOp     -> '=' | '<>' | '<' | '<=' | '>' | '>='
//     Exp       -> SignOpt Term @apply_sign AddTail
//     SignOpt   -> '+' | '-' | ε
//     AddTail   -> AddOp Term @additive AddTail | ε
//     AddOp     -> '+' | '-'
//     Term      -> Factor MulTail
//     MulTail   -> MulOp Factor @multiplicative MulTail | ε
//     MulOp     -> '*' | '/'
//     Factor    -> IDENT @load_name | INTEGER @load_integer | '(' Exp ')'
//
// 【悬空 else 为什么自然就对了】
//   递归下降是自顶向下的：进入 ElseOpt 时，超前词若还是 'else' 就吃掉它。
//   'else' 总是被**最近**的那个 if 拿走，因为内层 if 的 Statement 先被完整解析，
//   内层 ElseOpt 先看到 'else'。这正是教材里「else 归最近的 if」的定义，
//   不需要额外的标记栈。
//
// 【出错后怎么收场】
//   当前语句失败时按逆序退出受影响的规则。Body 或 StatementTail
//   跳过噪声至同步集，再展开后续可匹配语句。

#include "recursive_descent.hpp"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../grammar/syntax_error.hpp"
#include "pl0/diag.hpp"
#include "pl0/event.hpp"
#include "pl0/token.hpp"

namespace pl0::parse {
namespace {

using K = TokenKind;
using N = NontermId;
using A = ActionId;

/// 一次分析的全部可变状态。每个非终结符对应一个成员函数。
class Analyzer {
 public:
  Analyzer(EventSink& sink, DiagSink& diags, std::vector<Token>* scanned)
      : sink_(sink), errors_(sink, diags), scanned_(scanned), grammar_(grammar::strict_grammar()) {}

  void run(TokenStream& stream) {
    stream_ = &stream;
    prog();
  }

  void run_rule(TokenStream& stream, NontermId rule) {
    stream_ = &stream;
    switch (rule) {
      case N::Statement: statement(); break;
      case N::Body: body(); break;
      case N::Block: block(); break;
      default: break;
    }
  }

 private:
  // ------------------------------------------------------------------
  // 词法接口
  // ------------------------------------------------------------------

  /// 取当前超前词（必要时向词法器要一个）。
  const Token& look() {
    if (!next_) {
      next_ = stream_->next();
      if (scanned_) scanned_->push_back(*next_);
    }
    return *next_;
  }

  /// 吃掉当前超前词，并发出 Token 事件。
  void take() {
    const Token token = look();
    sink_.on_event({EventKind::Token, 0, &token, token.range, token.prov});
    last_ = SourceRange{token.range.file, token.range.end, token.range.end};
    ++consumed_;
    next_.reset();
  }

  // ------------------------------------------------------------------
  // 事件发出
  // ------------------------------------------------------------------

  /// Enter 锚在超前词起点（零宽）。返回锚点，供 Exit 复用。
  SourceRange enter(N id) {
    const Token& token = look();
    const SourceRange anchor{token.range.file, token.range.begin, token.range.begin};
    sink_.on_event({EventKind::Enter, static_cast<std::uint16_t>(id), nullptr, anchor});
    return anchor;
  }

  /// Exit 锚在本规则最后一个真实单词的终点；没消费单词时锚在 Enter 的锚点。
  void leave(N id, std::size_t before, const SourceRange& entry) {
    const SourceRange anchor = consumed_ == before ? entry : last_;
    sink_.on_event({EventKind::Exit, static_cast<std::uint16_t>(id), nullptr, anchor});
  }

  /// Action 锚在上一真实单词的终点（零宽）。
  void action(A id) {
    sink_.on_event({EventKind::Action, static_cast<std::uint16_t>(id), nullptr, last_});
  }

  /// 报一条语法诊断，并发出 Error 事件（契约 §4：诊断在上、恢复动作在下）。
  void fail(const grammar::SyntaxExpectation& expected) {
    if (!alive_) return;
    errors_.report(expected, look());
    alive_ = false;
  }

  void fail(N role) { fail(grammar::expect_rule(grammar_, role)); }

  void recover_statement() {
    if (alive_) return;
    while (!grammar::statement_sync(grammar_, look().kind)) next_.reset();
    alive_ = true;
  }

  bool expect(K kind) {
    if (!alive_) return false;
    if (look().kind != kind) {
      fail(grammar::expect_terminal(kind));
      return false;
    }
    take();
    return true;
  }

  // ------------------------------------------------------------------
  // 产生式
  // ------------------------------------------------------------------

  void prog() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::Prog);
    expect(K::KwProgram);
    if (alive_) expect(K::Ident);
    if (alive_) action(A::ProgramBegin);
    if (alive_) expect(K::Semicolon);
    if (alive_) block();
    if (alive_) expect(K::Eof);
    if (alive_) action(A::ProgramEnd);
    leave(N::Prog, before, entry);
  }

  void block() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::Block);
    constOpt();
    if (alive_) varOpt();
    if (alive_) procOpt();
    if (alive_) action(A::BlockReady);
    if (alive_) body();
    leave(N::Block, before, entry);
  }

  void constOpt() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::ConstOpt);
    if (alive_ && look().kind == K::KwConst) {
      expect(K::KwConst);
      if (alive_) constItem();
      if (alive_) constTail();
    }
    leave(N::ConstOpt, before, entry);
  }

  void constItem() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::ConstItem);
    expect(K::Ident);
    if (alive_) expect(K::Assign);
    if (alive_) expect(K::Integer);
    if (alive_) action(A::DeclareConst);
    leave(N::ConstItem, before, entry);
  }

  void constTail() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::ConstTail);
    if (alive_ && look().kind == K::Comma) {
      expect(K::Comma);
      if (alive_) constItem();
      if (alive_) constTail();
    }
    leave(N::ConstTail, before, entry);
  }

  void varOpt() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::VarOpt);
    if (alive_ && look().kind == K::KwVar) {
      expect(K::KwVar);
      if (alive_) varItem();
      if (alive_) varTail();
    }
    leave(N::VarOpt, before, entry);
  }

  void varItem() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::VarItem);
    expect(K::Ident);
    if (alive_) action(A::DeclareVar);
    leave(N::VarItem, before, entry);
  }

  void varTail() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::VarTail);
    if (alive_ && look().kind == K::Comma) {
      expect(K::Comma);
      if (alive_) varItem();
      if (alive_) varTail();
    }
    leave(N::VarTail, before, entry);
  }

  void procOpt() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::ProcOpt);
    if (alive_ && look().kind == K::KwProcedure) {
      procItem();
      if (alive_) procTail();
    }
    leave(N::ProcOpt, before, entry);
  }

  void procItem() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::ProcItem);
    expect(K::KwProcedure);
    if (alive_) expect(K::Ident);
    if (alive_) action(A::ProcBegin);
    if (alive_) expect(K::LParen);
    if (alive_) formalOpt();
    if (alive_) expect(K::RParen);
    if (alive_) expect(K::Semicolon);
    if (alive_) block();
    if (alive_) action(A::ProcEnd);
    leave(N::ProcItem, before, entry);
  }

  void procTail() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::ProcTail);
    if (alive_ && look().kind == K::Semicolon) {
      expect(K::Semicolon);
      if (alive_) procItem();
      if (alive_) procTail();
    }
    leave(N::ProcTail, before, entry);
  }

  void formalOpt() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::FormalOpt);
    if (alive_ && look().kind == K::Ident) {
      formalItem();
      if (alive_) formalTail();
    }
    leave(N::FormalOpt, before, entry);
  }

  void formalItem() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::FormalItem);
    expect(K::Ident);
    if (alive_) action(A::DeclareParam);
    leave(N::FormalItem, before, entry);
  }

  void formalTail() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::FormalTail);
    if (alive_ && look().kind == K::Comma) {
      expect(K::Comma);
      if (alive_) formalItem();
      if (alive_) formalTail();
    }
    leave(N::FormalTail, before, entry);
  }

  void body() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::Body);
    expect(K::KwBegin);
    if (alive_) {
      statement();
      const bool recovering = !alive_;
      recover_statement();
      statementTail(recovering);
      if (!(recovering && look().kind == K::KwElse)) expect(K::KwEnd);
    }
    leave(N::Body, before, entry);
  }

  void statementTail(bool recovering) {
    // 连续语句用显式栈保存入口，逆序发出退出事件，保持与原文法一致。
    struct Tail {
      std::size_t before;
      SourceRange entry;
    };
    std::vector<Tail> tails;
    for (;;) {
      tails.push_back({consumed_, enter(N::StatementTail)});
      if (look().kind != K::Semicolon &&
          !(recovering && grammar::starts_statement(grammar_, look().kind))) {
        break;
      }
      if (!expect(K::Semicolon)) alive_ = true;
      statement();
      recovering = !alive_;
      recover_statement();
    }
    for (auto it = tails.rbegin(); it != tails.rend(); ++it) {
      leave(N::StatementTail, it->before, it->entry);
    }
  }

  void statement() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::Statement);
    switch (look().kind) {
      case K::Ident:
        expect(K::Ident);
        if (alive_) expect(K::Assign);
        if (alive_) exp();
        if (alive_) action(A::Assign);
        break;
      case K::KwIf:
        expect(K::KwIf);
        condition_keyword(K::KwThen, A::IfThen);
        if (alive_) statement();
        if (alive_) elseOpt();
        if (alive_) action(A::IfEnd);
        break;
      case K::KwWhile:
        expect(K::KwWhile);
        if (alive_) action(A::WhileHead);
        condition_keyword(K::KwDo, A::WhileDo);
        if (alive_) statement();
        if (alive_) action(A::WhileEnd);
        break;
      case K::KwCall:
        expect(K::KwCall);
        if (alive_) expect(K::Ident);
        if (alive_) actualOpt();
        if (alive_) action(A::Call);
        break;
      case K::KwBegin:
        body();
        break;
      case K::KwRead:
        expect(K::KwRead);
        if (alive_) expect(K::LParen);
        if (alive_) readItem();
        if (alive_) readTail();
        if (alive_) expect(K::RParen);
        break;
      case K::KwWrite:
        expect(K::KwWrite);
        if (alive_) expect(K::LParen);
        if (alive_) writeItem();
        if (alive_) writeTail();
        if (alive_) expect(K::RParen);
        break;
      default:
        fail(N::Statement);
        break;
    }
    leave(N::Statement, before, entry);
  }

  void elseOpt() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::ElseOpt);
    if (alive_ && look().kind == K::KwElse) {
      expect(K::KwElse);
      if (alive_) action(A::IfElse);
      if (alive_) statement();
    }
    leave(N::ElseOpt, before, entry);
  }

  void actualOpt() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::ActualOpt);
    if (alive_ && look().kind == K::LParen) {
      expect(K::LParen);
      if (alive_) actualItem();
      if (alive_) actualTail();
      if (alive_) expect(K::RParen);
    }
    leave(N::ActualOpt, before, entry);
  }

  void actualItem() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::ActualItem);
    exp();
    if (alive_) action(A::Argument);
    leave(N::ActualItem, before, entry);
  }

  void actualTail() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::ActualTail);
    if (alive_ && look().kind == K::Comma) {
      expect(K::Comma);
      if (alive_) actualItem();
      if (alive_) actualTail();
    }
    leave(N::ActualTail, before, entry);
  }

  void readItem() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::ReadItem);
    expect(K::Ident);
    if (alive_) action(A::Read);
    leave(N::ReadItem, before, entry);
  }

  void readTail() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::ReadTail);
    if (alive_ && look().kind == K::Comma) {
      expect(K::Comma);
      if (alive_) readItem();
      if (alive_) readTail();
    }
    leave(N::ReadTail, before, entry);
  }

  void writeItem() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::WriteItem);
    exp();
    if (alive_) action(A::Write);
    leave(N::WriteItem, before, entry);
  }

  void writeTail() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::WriteTail);
    if (alive_ && look().kind == K::Comma) {
      expect(K::Comma);
      if (alive_) writeItem();
      if (alive_) writeTail();
    }
    leave(N::WriteTail, before, entry);
  }

  void condition_keyword(K keyword, A marker) {
    condition();
    const bool valid_condition = alive_;
    if (!alive_ && look().kind == keyword) alive_ = true;
    const bool matched = alive_ && expect(keyword);
    if (matched && valid_condition) action(marker);
    if (!matched && valid_condition && grammar::starts_statement(grammar_, look().kind)) {
      alive_ = true;
    }
  }

  void condition() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::Condition);
    if (alive_ && look().kind == K::KwOdd) {
      expect(K::KwOdd);
      if (alive_) exp();
      if (alive_) action(A::TestOdd);
    } else {
      exp();
      if (alive_) relOp();
      if (alive_) exp();
      if (alive_) action(A::Compare);
    }
    leave(N::Condition, before, entry);
  }

  void relOp() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::RelOp);
    switch (look().kind) {
      case K::Eq:
      case K::Ne:
      case K::Lt:
      case K::Le:
      case K::Gt:
      case K::Ge:
        take();
        break;
      default:
        fail(N::RelOp);
        break;
    }
    leave(N::RelOp, before, entry);
  }

  void exp() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::Exp);
    signOpt();
    if (alive_) term();
    if (alive_) action(A::ApplySign);
    if (alive_) addTail();
    leave(N::Exp, before, entry);
  }

  void signOpt() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::SignOpt);
    if (alive_ && (look().kind == K::Plus || look().kind == K::Minus)) take();
    leave(N::SignOpt, before, entry);
  }

  void addTail() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::AddTail);
    if (alive_ && (look().kind == K::Plus || look().kind == K::Minus)) {
      addOp();
      if (alive_) term();
      if (alive_) action(A::Additive);
      if (alive_) addTail();
    }
    leave(N::AddTail, before, entry);
  }

  void addOp() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::AddOp);
    if (alive_ && (look().kind == K::Plus || look().kind == K::Minus)) take();
    leave(N::AddOp, before, entry);
  }

  void term() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::Term);
    factor();
    if (alive_) mulTail();
    leave(N::Term, before, entry);
  }

  void mulTail() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::MulTail);
    if (alive_ && (look().kind == K::Star || look().kind == K::Slash)) {
      mulOp();
      if (alive_) factor();
      if (alive_) action(A::Multiplicative);
      if (alive_) mulTail();
    }
    leave(N::MulTail, before, entry);
  }

  void mulOp() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::MulOp);
    if (alive_ && (look().kind == K::Star || look().kind == K::Slash)) take();
    leave(N::MulOp, before, entry);
  }

  void factor() {
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::Factor);
    switch (look().kind) {
      case K::Ident:
        expect(K::Ident);
        if (alive_) action(A::LoadName);
        break;
      case K::Integer:
        expect(K::Integer);
        if (alive_) action(A::LoadInteger);
        break;
      case K::LParen:
        expect(K::LParen);
        if (alive_) exp();
        if (alive_) expect(K::RParen);
        break;
      default:
        fail(N::Factor);
        break;
    }
    leave(N::Factor, before, entry);
  }

  // ------------------------------------------------------------------
  // 状态
  // ------------------------------------------------------------------

  TokenStream* stream_ = nullptr;
  EventSink& sink_;
  grammar::SyntaxErrors errors_;
  std::vector<Token>* scanned_;
  const grammar::Grammar& grammar_;

  std::optional<Token> next_;
  SourceRange last_{};          ///< 最后一个已消费单词的终点（零宽）
  std::size_t consumed_ = 0;    ///< 已发出 Token 事件的单词数
  bool alive_ = true;           ///< 出错后不再展开新规则
};

}  // namespace

void RecursiveDescentParser::parse(TokenStream& stream, EventSink& sink, DiagSink& diags) {
  Analyzer analyzer(sink, diags, scanned_);
  analyzer.run(stream);
}

void RecursiveDescentParser::parse_rule(NontermId rule, TokenStream& stream, EventSink& sink,
                                        DiagSink& diags) {
  if (rule != NontermId::Statement && rule != NontermId::Body && rule != NontermId::Block) {
    throw std::invalid_argument("parse_rule 只支持 Statement、Body、Block");
  }
  Analyzer analyzer(sink, diags, scanned_);
  analyzer.run_rule(stream, rule);
}

}  // namespace pl0::parse
