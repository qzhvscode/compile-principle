// src/parse/opg_parser.cpp —— 算符优先分析器（引擎④）的实现。
//
// 【定位（实现方案 §5.2）】
//   引擎④是「表达式子分析器」：语句、块、声明等非表达式部分与引擎①（递归
//   下降）完全相同；只有表达式（Exp 及内部层次）用**算符优先**算法。运算符
//   优先级由 src/grammar/opg.hpp 的 FIRSTVT/LASTVT 算出的优先关系表驱动。
//
// 【算符优先 vs 递归下降】
//   递归下降按文法层次递归：exp() → term() → factor()，乘除在乘除函数里、加减在
//   加减函数里，优先级「写死在调用结构里」。算符优先则把表达式看成「运算数 +
//   运算符」的线性流，用优先关系表（⋖ 移进、⋗ 归约、≐ 配对）驱动一个显式栈，
//   优先级「由表决定」。两份独立实现给出同一串事件流，才能证明事件流是语法树
//   的函数（独创点①）。
//
// 【为什么先建树再重放】
//   算符优先是自底向上、左结合归约；严格文法却是右递归（AddTail -> AddOp Term
//   AddTail）。为了让事件流与递归下降逐条一致，归约时把「运算项」追加到
//   AddTail/MulTail 的右递归链上，构造成严格文法的树，最后用 tree.hpp 的
//   EventReplayer 按规范先序重放。
//
// 【映射规则（contracts.md §5.9：OPG 表达式映射回严格文法）】
//   左递归子文法        →  严格文法（右递归）
//     E -> E + T           Exp -> SignOpt Term @apply_sign AddTail
//     E -> E - T           其中 AddTail -> AddOp Term @additive AddTail
//     T -> T * F           Term -> Factor MulTail
//     T -> T / F           其中 MulTail -> MulOp Factor @multiplicative MulTail
//     F -> (E) | IDENT     Factor -> '(' Exp ')' | IDENT @load_name | INTEGER
//     F -> INTEGER         @load_integer

#include "opg_parser.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../grammar/opg.hpp"
#include "../grammar/syntax_error.hpp"
#include "pl0/diag.hpp"
#include "pl0/event.hpp"
#include "pl0/token.hpp"
#include "tree.hpp"

namespace pl0::parse {
namespace {

using K = TokenKind;
using N = NontermId;
using A = ActionId;

/// 一次分析的全部可变状态。非表达式部分与引擎①（recursive_descent.cpp）完全一致，
/// 只有 exp() 及其内部的表达式部分用算符优先栈重写。
class Analyzer {
 public:
  Analyzer(EventSink& sink, DiagSink& diags, std::vector<Token>* scanned,
           const grammar::OpgTable& table, const grammar::Grammar& grammar)
      : sink_(sink), errors_(sink, diags), scanned_(scanned), grammar_(grammar), table_(table) {}

  void run(TokenStream& stream) {
    stream_ = &stream;
    prog();
  }

 private:
  // ------------------------------------------------------------------
  // 词法接口（与引擎①一致）
  // ------------------------------------------------------------------

  const Token& look() {
    if (!next_) {
      next_ = stream_->next();
      if (scanned_) scanned_->push_back(*next_);
    }
    return *next_;
  }

  void take() {
    const Token token = look();
    sink_.on_event({EventKind::Token, 0, &token, token.range, token.prov});
    last_ = SourceRange{token.range.file, token.range.end, token.range.end};
    ++consumed_;
    next_.reset();
  }

  SourceRange enter(N id) {
    const Token& token = look();
    const SourceRange anchor{token.range.file, token.range.begin, token.range.begin};
    sink_.on_event({EventKind::Enter, static_cast<std::uint16_t>(id), nullptr, anchor});
    return anchor;
  }

  void leave(N id, std::size_t before, const SourceRange& entry) {
    const SourceRange anchor = consumed_ == before ? entry : last_;
    sink_.on_event({EventKind::Exit, static_cast<std::uint16_t>(id), nullptr, anchor});
  }

  void action(A id) {
    sink_.on_event({EventKind::Action, static_cast<std::uint16_t>(id), nullptr, last_});
  }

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
  // 非表达式产生式（与引擎①逐字一致）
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
    const std::size_t before = consumed_;
    const SourceRange entry = enter(N::StatementTail);
    if (look().kind == K::Semicolon ||
        (recovering && grammar::starts_statement(grammar_, look().kind))) {
      if (!expect(K::Semicolon)) alive_ = true;
      statement();
      const bool damaged = !alive_;
      recover_statement();
      statementTail(damaged);
    }
    leave(N::StatementTail, before, entry);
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

  // ------------------------------------------------------------------
  // 表达式：算符优先（引擎④的核心，区别于引擎①的递归下降）
  //
  // 递归下降按文法层次递归：exp() → term() → factor()，优先级「写死在调用
  // 结构里」。算符优先则把表达式看成「运算数 + 运算符」的线性流，用优先关系
  // 表（src/grammar/opg.hpp 的 FIRSTVT/LASTVT 算出）驱动一个显式的
  // 「运算符栈 + 运算数栈」：⋖ 移进、⋗ 归约、≐ 括号配对。优先级由表决定，
  // 与递归下降是两份独立实现。
  //
  // 算符优先是自底向上、左结合归约；严格文法却是右递归（AddTail -> AddOp
  // Term AddTail）。所以这里先「建树」，把算符优先的归约结果映射回严格文法
  // 的右递归层次，再用 tree.hpp 的 EventReplayer 按规范先序重放，事件流与
  // 递归下降逐条一致。
  // ------------------------------------------------------------------

  /// 静默看下一个词（不消费）。复用 next_ 缓冲。
  const Token& peek() {
    if (!next_) {
      next_ = stream_->next();
      if (scanned_) scanned_->push_back(*next_);
    }
    return *next_;
  }

  /// 静默消费下一个词（不发事件、不推进 consumed_/last_），返回它的拷贝。
  Token consume() {
    const Token t = peek();
    next_.reset();
    return t;
  }

  /// 表达式入口。用算符优先建整棵 Exp 树（含 Exp 根），EventReplayer 按规范
  /// 先序重放（发 Enter/Exit/Token/Action，锚点由 EventReplayer 统一算），
  /// 再同步 consumed_/last_ 给外层。
  void exp() {
    if (!alive_) return;
    TreeNode tree = buildExp();
    EventReplayer replayer(sink_, errors_);
    // 边界超前词 = 表达式之后的第一个词（peek 的结果），供空的 ε 节点（空
    // MulTail/AddTail）的 Enter 锚点使用——它们应锚在「树外下一个词」的起点，
    // 与递归下降的 look() 一致。
    replayer.set_boundary(peek());
    replayer.replay(tree);
    // 同步状态：consumed_ 增加树里的 Token 数，last_ 更新到最后一个词终点。
    std::size_t tokens = 0;
    const Token* lastTok = nullptr;
    auto walk = [&](auto&& self, const TreeNode& n) -> void {
      if (n.kind == TreeNode::Kind::Terminal) {
        ++tokens;
        lastTok = &n.token;
        return;
      }
      for (const TreeNode& c : n.children) self(self, c);
    };
    walk(walk, tree);
    consumed_ += tokens;
    if (lastTok) {
      last_ = SourceRange{lastTok->range.file, lastTok->range.end, lastTok->range.end};
    }
  }

  /// 构造非终结符节点。
  static TreeNode nonterm(std::uint16_t id) {
    TreeNode n;
    n.kind = TreeNode::Kind::Nonterminal;
    n.nonterm = id;
    return n;
  }

  /// 构造动作节点（名字不含 @）。
  static TreeNode act(const char* name) {
    TreeNode n;
    n.kind = TreeNode::Kind::Action;
    n.action = name;
    return n;
  }

  /// 构造终结符节点。
  static TreeNode termNode(const Token& t) {
    TreeNode n;
    n.kind = TreeNode::Kind::Terminal;
    n.token = t;
    return n;
  }

  // ------------------------------------------------------------------
  // 算符优先栈（引擎④的核心）
  //
  // 两张栈：运算符栈 ops_ 与运算数栈 operands_。每一步只看**栈顶运算符**与
  // **超前运算符**在优先关系表里的关系（FIRSTVT/LASTVT 算出，见 opg.hpp）：
  //     ⋖（Less）    移进：把超前运算符压栈，继续读一个运算数
  //     ⋗（Greater） 归约：栈顶运算符先结合（左结合、高优先级都表现为 ⋗）
  //     ≐（Equal）   只出现在括号配对；本实现把括号放在 Factor 里递归处理
  // 表达式结束时把栈里剩下的运算符按 ⋗ 依次归约，得到整棵表达式树。
  //
  // 归约产物是**左递归子文法**的 E/T 节点（E -> E+T、T -> T*F）。严格文法是
  // 右递归（AddTail/MulTail），所以归约时把运算项**追加到右递归链的链尾**，
  // 得到与递归下降逐字相同的树；事件由 EventReplayer 统一重放。
  // ------------------------------------------------------------------

  /// 运算数在左递归子文法里的层次，决定归约后挂到哪一层。
  enum class Level : std::uint8_t { Factor, Term, Exp };

  struct Operand {
    TreeNode node;
    Level level = Level::Factor;
  };

  static bool is_binary(K kind) {
    return kind == K::Plus || kind == K::Minus || kind == K::Star || kind == K::Slash;
  }

  /// 把运算数补成 Term（Factor 包一层空 MulTail），与严格文法一致。
  static TreeNode as_term(Operand operand) {
    if (operand.level == Level::Term) return std::move(operand.node);
    TreeNode term = nonterm(static_cast<std::uint16_t>(N::Term));
    term.children.push_back(std::move(operand.node));                 // Factor
    term.children.push_back(nonterm(static_cast<std::uint16_t>(N::MulTail)));  // ε
    return term;
  }

  /// MulTail -> MulOp Factor @multiplicative MulTail（新建一步）。
  static std::vector<TreeNode> mul_step(const Token& op, TreeNode factor) {
    TreeNode mulOp = nonterm(static_cast<std::uint16_t>(N::MulOp));
    mulOp.children.push_back(termNode(op));
    std::vector<TreeNode> step;
    step.push_back(std::move(mulOp));
    step.push_back(std::move(factor));
    step.push_back(act("multiplicative"));
    step.push_back(nonterm(static_cast<std::uint16_t>(N::MulTail)));
    return step;
  }

  /// AddTail -> AddOp Term @additive AddTail（新建一步）。
  static std::vector<TreeNode> add_step(const Token& op, TreeNode term) {
    TreeNode addOp = nonterm(static_cast<std::uint16_t>(N::AddOp));
    addOp.children.push_back(termNode(op));
    std::vector<TreeNode> step;
    step.push_back(std::move(addOp));
    step.push_back(std::move(term));
    step.push_back(act("additive"));
    step.push_back(nonterm(static_cast<std::uint16_t>(N::AddTail)));
    return step;
  }

  /// E1 + T2 / E1 - T2：把 (AddOp T2 @additive) 追加到 Exp 的 AddTail 链尾。
  static TreeNode append_add(Operand left, const Token& op, Operand right) {
    TreeNode term = as_term(std::move(right));
    if (left.level != Level::Exp) {
      TreeNode exp = nonterm(static_cast<std::uint16_t>(N::Exp));
      exp.children.push_back(nonterm(static_cast<std::uint16_t>(N::SignOpt)));  // 前导符号稍后补
      exp.children.push_back(as_term(std::move(left)));
      exp.children.push_back(act("apply_sign"));
      TreeNode tail = nonterm(static_cast<std::uint16_t>(N::AddTail));
      tail.children = add_step(op, std::move(term));
      exp.children.push_back(std::move(tail));
      return exp;
    }
    TreeNode exp = std::move(left.node);
    TreeNode* tail = &exp.children.back();  // 走到底：空的 AddTail 就是链尾
    while (!tail->children.empty()) tail = &tail->children.back();
    tail->children = add_step(op, std::move(term));
    return exp;
  }

  /// T1 * F2 / T1 / F2：把 (MulOp F2 @multiplicative) 追加到 Term 的 MulTail 链尾。
  static TreeNode append_mul(Operand left, const Token& op, Operand right) {
    TreeNode factor = std::move(right.node);  // 运算符之后读到的总是 Factor
    if (left.level != Level::Term) {
      TreeNode term = nonterm(static_cast<std::uint16_t>(N::Term));
      term.children.push_back(std::move(left.node));  // Factor
      TreeNode tail = nonterm(static_cast<std::uint16_t>(N::MulTail));
      tail.children = mul_step(op, std::move(factor));
      term.children.push_back(std::move(tail));
      return term;
    }
    TreeNode term = std::move(left.node);
    TreeNode* tail = &term.children.back();
    while (!tail->children.empty()) tail = &tail->children.back();
    tail->children = mul_step(op, std::move(factor));
    return term;
  }

  TreeNode expression_error(grammar::SyntaxExpectation expected) {
    alive_ = false;
    TreeNode error;
    error.kind = TreeNode::Kind::Error;
    error.token = peek();
    error.recovery = std::make_shared<SyntaxRecovery>(SyntaxRecovery{error.token, std::move(expected)});
    return error;
  }

  /// 一次归约：弹出栈顶运算符与两个运算数，合成一个更高层的运算数。
  void reduce_once(std::vector<Token>& ops, std::vector<Operand>& operands) {
    const Token op = ops.back();
    ops.pop_back();
    if (operands.size() < 2) {
      throw std::logic_error("算符优先归约缺少操作数");
    }
    Operand right = std::move(operands.back());
    operands.pop_back();
    Operand left = std::move(operands.back());
    operands.pop_back();

    Operand result;
    if (op.kind == K::Star || op.kind == K::Slash) {
      result.level = Level::Term;
      result.node = append_mul(std::move(left), op, std::move(right));
    } else {
      result.level = Level::Exp;
      result.node = append_add(std::move(left), op, std::move(right));
    }
    operands.push_back(std::move(result));
  }

  /// 用优先关系表驱动一个显式栈，分析「运算数 (运算符 运算数)*」。
  Operand precedence_parse() {
    std::vector<Token> ops;
    std::vector<Operand> operands;
    auto push_factor = [&](std::optional<K> left_op) {
      const auto kind = peek().kind;
      const auto factor = static_cast<std::uint16_t>(N::Factor);
      if (!grammar_.first(factor).contains(kind) ||
          (left_op && table_.relation(*left_op, kind) != grammar::OpgRelation::Less)) {
        TreeNode invalid = nonterm(factor);
        invalid.children.push_back(expression_error(grammar::expect_rule(grammar_, N::Factor)));
        operands.push_back({std::move(invalid), Level::Factor});
      } else {
        operands.push_back({buildFactor(), Level::Factor});
      }
    };
    push_factor(std::nullopt);

    while (alive_ && is_binary(peek().kind)) {
      const Token op = peek();
      consume();
      // ⋗ 就先把栈顶运算符归约掉（可能连续归约几个），再做移进。
      while (alive_ && !ops.empty() &&
             table_.relation(ops.back().kind, op.kind) == grammar::OpgRelation::Greater) {
        reduce_once(ops, operands);
      }
      ops.push_back(op);
      push_factor(op.kind);
    }
    while (!ops.empty()) reduce_once(ops, operands);

    if (operands.empty()) return Operand{nonterm(static_cast<std::uint16_t>(N::Factor)), Level::Factor};
    return std::move(operands.back());
  }

  /// 表达式入口：SignOpt + 算符优先主体，组装成严格文法的 Exp 树。
  TreeNode buildExp() {
    // Exp -> SignOpt Term @apply_sign AddTail
    TreeNode signOpt = nonterm(static_cast<std::uint16_t>(N::SignOpt));
    if (peek().kind == K::Plus || peek().kind == K::Minus) {
      signOpt.children.push_back(termNode(consume()));
    }
    if (!alive_) return nonterm(static_cast<std::uint16_t>(N::Exp));

    Operand result = precedence_parse();

    // 已经有 Exp 节点（内部含占位 SignOpt）：把真正的前导符号补到最前。
    if (result.level == Level::Exp) {
      TreeNode exp = std::move(result.node);
      exp.children.front() = std::move(signOpt);
      return exp;
    }

    TreeNode exp = nonterm(static_cast<std::uint16_t>(N::Exp));
    exp.children.push_back(std::move(signOpt));
    exp.children.push_back(as_term(std::move(result)));
    exp.children.push_back(act("apply_sign"));
    exp.children.push_back(nonterm(static_cast<std::uint16_t>(N::AddTail)));
    return exp;
  }

  /// 构建 Factor：IDENT @load_name | INTEGER @load_integer | '(' Exp ')'。
  /// 括号在这里递归调用 buildExp（教材 S32 的表达式分析子程序写法），
  /// 所以 ≐ 关系不需要进运算符栈。
  TreeNode buildFactor() {
    TreeNode f = nonterm(static_cast<std::uint16_t>(N::Factor));
    const Token& t = peek();
    if (t.kind == K::Ident) {
      f.children.push_back(termNode(consume()));
      f.children.push_back(act("load_name"));
    } else if (t.kind == K::Integer) {
      f.children.push_back(termNode(consume()));
      f.children.push_back(act("load_integer"));
    } else if (t.kind == K::LParen) {
      f.children.push_back(termNode(consume()));   // '('
      f.children.push_back(buildExp());            // 递归 Exp
      if (!alive_) return f;
      if (peek().kind == K::RParen) {
        f.children.push_back(termNode(consume()));  // ')'
      } else {
        f.children.push_back(expression_error(grammar::expect_terminal(K::RParen)));
      }
    } else {
      f.children.push_back(expression_error(grammar::expect_rule(grammar_, N::Factor)));
    }
    return f;
  }

  // ------------------------------------------------------------------
  // 状态
  // ------------------------------------------------------------------

  TokenStream* stream_ = nullptr;
  EventSink& sink_;
  grammar::SyntaxErrors errors_;
  std::vector<Token>* scanned_;
  const grammar::Grammar& grammar_;
  const grammar::OpgTable& table_;  ///< 优先关系表（由 src/grammar/opg 算出）
  std::optional<Token> next_;
  std::size_t consumed_ = 0;
  SourceRange last_{};
  bool alive_ = true;
};

}  // namespace

struct OPGParser::Impl {
  grammar::OpgTable table;
};

OPGParser::OPGParser(std::vector<Token>* scanned, std::string grammarPath)
    : scanned_(scanned) {
  std::string error;
  const bool loaded = grammarPath.empty()
      ? grammar::Grammar::load_text(grammar::embedded_pl0_grammar(), grammar_, error)
      : grammar::Grammar::load(grammarPath, grammar_, error);
  if (!loaded) {
    error_ = error;
    return;
  }
  auto impl = std::make_unique<Impl>();
  impl->table = grammar::OpgTable::build();
  impl_ = std::move(impl);
  ready_ = true;
}

OPGParser::~OPGParser() = default;

void OPGParser::parse(TokenStream& stream, EventSink& sink, DiagSink& diags) {
  if (!ready_) {
    Diag diag;
    diag.code = diag_code::kUnexpectedToken;
    diag.message = error_;
    diags.report(std::move(diag));
    return;
  }
  Analyzer analyzer(sink, diags, scanned_, impl_->table, grammar_);
  analyzer.run(stream);
}

}  // namespace pl0::parse
