// src/parse/slr_parser.cpp —— SLR(1) 分析器（引擎③，自底向上）的实现。
//
// 【算法（课件第 4 章 LR 分析）】
//   1. 增广文法：S' -> Prog（prods_[0]）。
//   2. LR(0) 项目集规范族：
//        closure(I) = I ∪ { B -> ·γ | A -> α·Bβ ∈ I }
//        goto(I, X)  = { A -> αX·β | A -> α·Xβ ∈ I } 再取闭包
//      用「项目集 → 状态编号」映射去重，工作表算法求闭包。
//   3. ACTION / GOTO 表（SLR(1)：LR(0) 项目集 + FOLLOW 提供归约前瞻）：
//        A -> α·aβ  → 移进 a，目标 goto(I, a)
//        A -> α·    → 在 FOLLOW(A) 上归约 A -> α
//        S'->Prog·  → 在 EOF 上接受
//   4. 冲突消解（与另外三个引擎统一，都按「移进优先」）：
//        移进-归约冲突 → 保留移进（悬空 else：else 归最近的 if）
//        归约-归约冲突 → 保留产生式编号小的
//
// 【事件流重放】
//   自底向上的分析器先归约内层、再归约外层。归约时把右部子树和动作攒成一个
//   新的非终结符子树（TreeNode），整棵树归约完（得到 Prog）后，按规范先序
//   重放成事件流（tree.hpp 的 EventReplayer）。动作在产生式右部里的位置、
//   锚点规则都只有 tree.hpp 一套实现，四个引擎因此逐条相同。
//
#include "slr_parser.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "pl0/diag.hpp"
#include "pl0/event.hpp"
#include "pl0/token.hpp"
#include "tree.hpp"
#include "ll1_parser.hpp"

namespace pl0::parse {
namespace {

using K = TokenKind;

/// LR(0) 项目：点在第 production 条产生式的第 dot 个符号之后。
struct LR0Item {
  int production = 0;
  int dot = 0;
  bool operator==(const LR0Item& other) const {
    return production == other.production && dot == other.dot;
  }
  bool operator<(const LR0Item& other) const {
    return production != other.production ? production < other.production : dot < other.dot;
  }
};

/// SLR 表。productions() 下标 0 是增广产生式 S' -> Prog。
class SLRTable {
 public:
  /// 增广文法里的产生式：lhs 是 NontermId（增广产生式 lhs=0），rhs 是符号列表。
  struct Production {
    std::uint16_t lhs = 0;          ///< NontermId；增广产生式为 0
    std::vector<grammar::Symbol> rhs;
    int original = -1;              ///< 原文法 productions() 里的下标；增广产生式为 -1
  };

  enum class Action : std::uint8_t { Error, Shift, Reduce, Accept };

  struct Cell {
    Action kind = Action::Error;
    int value = -1;  ///< Shift/Reduce：目标状态 / 产生式下标
  };

  static bool build(const grammar::Grammar& g, SLRTable& out);

  const std::vector<Production>& productions() const { return productions_; }
  const Cell& action(int state, TokenKind terminal) const {
    return action_[state][static_cast<std::size_t>(terminal)];
  }
  int goton(int state, std::uint16_t nonterm) const {
    return goto_[state][nonterm];
  }
  grammar::SyntaxExpectation expectation(int state, const grammar::Grammar& grammar) const;

 private:
  std::vector<LR0Item> closure(const std::vector<LR0Item>& seed) const;
  std::vector<LR0Item> go(const std::vector<LR0Item>& items,
                          const grammar::Symbol& symbol) const;

  std::vector<Production> productions_;
  std::vector<std::vector<Cell>> action_;  ///< [state][TokenKind]
  std::vector<std::vector<LR0Item>> items_;
  std::vector<std::vector<int>> goto_;     ///< [state][NontermId]
};

std::vector<LR0Item> SLRTable::closure(const std::vector<LR0Item>& seed) const {
  std::vector<LR0Item> result = seed;
  std::vector<LR0Item> work = seed;
  while (!work.empty()) {
    const LR0Item item = work.back();
    work.pop_back();
    const Production& p = productions_[static_cast<std::size_t>(item.production)];
    if (item.dot >= static_cast<int>(p.rhs.size())) continue;
    const grammar::Symbol& b = p.rhs[static_cast<std::size_t>(item.dot)];
    if (b.kind != grammar::Symbol::Kind::Nonterminal) continue;
    for (std::size_t j = 0; j < productions_.size(); ++j) {
      if (productions_[j].lhs != b.id) continue;
      const LR0Item ni{static_cast<int>(j), 0};
      if (std::find(result.begin(), result.end(), ni) == result.end()) {
        result.push_back(ni);
        work.push_back(ni);
      }
    }
  }
  return result;
}

std::vector<LR0Item> SLRTable::go(const std::vector<LR0Item>& items,
                                  const grammar::Symbol& symbol) const {
  std::vector<LR0Item> seed;
  for (const LR0Item& item : items) {
    const Production& p = productions_[static_cast<std::size_t>(item.production)];
    if (item.dot >= static_cast<int>(p.rhs.size())) continue;
    const grammar::Symbol& s = p.rhs[static_cast<std::size_t>(item.dot)];
    if (s.kind != symbol.kind) continue;
    if (s.kind == grammar::Symbol::Kind::Terminal && s.id != symbol.id) continue;
    if (s.kind == grammar::Symbol::Kind::Nonterminal && s.id != symbol.id) continue;
    if (s.kind == grammar::Symbol::Kind::Action && s.text != symbol.text) continue;
    seed.push_back(LR0Item{item.production, item.dot + 1});
  }
  if (seed.empty()) return {};
  return closure(seed);
}

bool SLRTable::build(const grammar::Grammar& g, SLRTable& out) {
  out = SLRTable();

  // —— 1. 增广文法 ——
  {
    Production aug;
    aug.lhs = 0;
    aug.rhs.push_back(grammar::Symbol{grammar::Symbol::Kind::Nonterminal,
                                      std::string(nonterm_name(static_cast<NontermId>(g.start()))),
                                      g.start()});
    aug.original = -1;
    out.productions_.push_back(std::move(aug));
  }
  for (const grammar::Production& p : g.productions()) {
    Production q;
    q.lhs = p.lhs;
    // 动作符号不占符号栈位置（它不消费输入，是 ε）：从 rhs 里剥离，
    // 只保留终结符与非终结符；动作的**位置信息**仍在原文法产生式里，
    // 归约时按原文法 rhs（含动作）重放。这是 SLR 建表的关键——
    // LR(0) 项目集的「点」只该停在真正的文法符号上。
    for (const grammar::Symbol& s : p.rhs) {
      if (s.kind == grammar::Symbol::Kind::Action) continue;
      q.rhs.push_back(s);
    }
    q.original = static_cast<int>(p.index);
    out.productions_.push_back(std::move(q));
  }

  // —— 2. LR(0) 项目集规范族 ——
  std::map<std::vector<LR0Item>, int> index;
  std::vector<std::vector<LR0Item>> states;
  {
    std::vector<LR0Item> start = out.closure({LR0Item{0, 0}});
    index[start] = 0;
    states.push_back(std::move(start));
  }

  // —— 2~3. 单循环：算 LR(0) 项目集规范族 + 填 ACTION/GOTO 表 ——
  // 关键：cur 用**值拷贝**（不是引用），因为循环内 states.push_back 会触发
  // vector 重分配，引用会悬空。转移边在「发现新状态」时由 index 唯一确定，
  // 同一轮里即可正确填写 ACTION/GOTO。
  // 状态数未知，预分配上限 = 产生式数 × 右部符号数（远远够用），
  // 避免循环内 push_back 触发引用悬空。
  const std::size_t max_states =
      out.productions_.size() * 8 + 16;  // 足够大的安全上限
  const auto nterm_count = g.nonterminals().size() + 1;  // +1 给增广
  out.action_.assign(max_states,
                     std::vector<Cell>(static_cast<std::size_t>(TokenKind::Count_), Cell{}));
  out.goto_.assign(max_states, std::vector<int>(nterm_count, -1));

  for (std::size_t i = 0; i < states.size(); ++i) {
    const std::vector<LR0Item> cur = states[i];  // 值拷贝，避免悬空引用

    // 收集当前状态点后面可能的所有符号（去重）。
    std::vector<grammar::Symbol> symbols;
    for (const LR0Item& item : cur) {
      const Production& p = out.productions_[static_cast<std::size_t>(item.production)];
      if (item.dot >= static_cast<int>(p.rhs.size())) continue;
      const grammar::Symbol& s = p.rhs[static_cast<std::size_t>(item.dot)];
      bool seen = false;
      for (const grammar::Symbol& q : symbols) {
        if (q.kind != s.kind) continue;
        if (q.kind == grammar::Symbol::Kind::Terminal && q.id == s.id) { seen = true; break; }
        if (q.kind == grammar::Symbol::Kind::Nonterminal && q.id == s.id) { seen = true; break; }
        if (q.kind == grammar::Symbol::Kind::Action && q.text == s.text) { seen = true; break; }
      }
      if (!seen) symbols.push_back(s);
    }

    // 移进 / GOTO（边）。Action 符号不产生状态转移（它不消费输入，是 ε）。
    for (const grammar::Symbol& s : symbols) {
      const std::vector<LR0Item> next = out.go(cur, s);
      if (next.empty()) continue;
      auto it = index.find(next);
      int target;
      if (it == index.end()) {
        target = static_cast<int>(states.size());
        index[next] = target;
        states.push_back(next);
        // 新状态：ACTION/GOTO 表按需扩一行。
      } else {
        target = it->second;
      }
      if (s.kind == grammar::Symbol::Kind::Terminal) {
        Cell& cell = out.action_[i][static_cast<std::size_t>(s.id)];
        cell.kind = Action::Shift;
        cell.value = target;
      } else if (s.kind == grammar::Symbol::Kind::Nonterminal) {
        out.goto_[i][s.id] = target;
      }
    }

    // 归约与接受。
    for (const LR0Item& item : cur) {
      const Production& p = out.productions_[static_cast<std::size_t>(item.production)];
      if (item.dot != static_cast<int>(p.rhs.size())) continue;
      if (item.production == 0) {
        // 增广产生式归约完成 → 接受。
        out.action_[i][static_cast<std::size_t>(K::Eof)].kind = Action::Accept;
        continue;
      }
      // A -> α·：在 FOLLOW(A) 上归约。
      const auto follow = g.follow(p.lhs);
      for (TokenKind la : follow.list()) {
        Cell& cell = out.action_[i][static_cast<std::size_t>(la)];
        if (cell.kind == Action::Error) {
          cell.kind = Action::Reduce;
          cell.value = item.production;
        }
        // 已有移进 → 移进-归约冲突，移进优先（不动）。
        // 已有归约 → 归约-归约冲突，保留编号小的（item.production 更大，不动）。
      }
    }
  }

  // 收缩到实际状态数。
  out.action_.resize(states.size());
  out.goto_.resize(states.size());
  out.items_ = std::move(states);
  return true;
}

grammar::SyntaxExpectation SLRTable::expectation(int state, const grammar::Grammar& grammar) const {
  const grammar::Symbol* common = nullptr;
  bool uniform = true;
  for (const auto& item : items_[state]) {
    if (item.dot == 0 && item.production != 0) continue;  // 闭包项不是核心项。
    const auto& rhs = productions_[static_cast<std::size_t>(item.production)].rhs;
    if (static_cast<std::size_t>(item.dot) == rhs.size()) {
      uniform = false;
      break;
    }
    const auto& symbol = rhs[static_cast<std::size_t>(item.dot)];
    if (common && (symbol.kind != common->kind || symbol.id != common->id)) {
      uniform = false;
      break;
    }
    common = &symbol;
  }
  if (uniform && common) {
    if (common->kind == grammar::Symbol::Kind::Terminal) {
      return grammar::expect_terminal(static_cast<K>(common->id));
    }
    return grammar::expect_rule(grammar, static_cast<NontermId>(common->id));
  }

  grammar::SyntaxExpectation accepted;
  for (K kind : grammar.terminals()) {
    if (action(state, kind).kind != Action::Error) accepted.terminals.insert(kind);
  }
  return accepted;
}

class PrefixStream final : public TokenStream {
 public:
  PrefixStream(const std::vector<Token>& prefix, TokenStream& source, std::vector<Token>* scanned)
      : prefix_(prefix), source_(source), scanned_(scanned) {}

  Token next() override {
    if (cursor_ < prefix_.size()) return prefix_[cursor_++];
    auto token = source_.next();
    if (scanned_) scanned_->push_back(token);
    return token;
  }

 private:
  const std::vector<Token>& prefix_;
  TokenStream& source_;
  std::vector<Token>* scanned_;
  std::size_t cursor_ = 0;
};

/// 把文法符号转成 TreeNode（终结符用 token，非终结符用 nonterm，动作用 action）。
struct StackEntry {
  bool terminal = false;
  std::uint16_t nonterm = 0;  ///< 非终结符：NontermId
  TreeNode node;            ///< 归约后的子树（终结符时 node 是终结符节点）
};

}  // namespace

struct SLRParser::Impl {
  SLRTable table;
  grammar::LL1Table predictive;
};

SLRParser::SLRParser(std::vector<Token>* scanned, std::string grammarPath)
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
  if (!SLRTable::build(grammar_, impl->table)) {
    error_ = "SLR 表构建失败";
    return;
  }
  grammar::LL1Table::build(grammar_, impl->predictive);
  impl_ = std::move(impl);
  ready_ = true;
}

SLRParser::~SLRParser() = default;

void SLRParser::parse(TokenStream& stream, EventSink& sink, DiagSink& diags) {
  if (!ready_) {
    Diag diag;
    diag.code = diag_code::kUnexpectedToken;
    diag.message = error_;
    diags.report(std::move(diag));
    return;
  }

  std::optional<Token> lookahead;
  std::vector<Token> prefix;
  auto look = [&]() -> const Token& {
    if (!lookahead) {
      lookahead = stream.next();
      if (scanned_) scanned_->push_back(*lookahead);
      prefix.push_back(*lookahead);
    }
    return *lookahead;
  };

  std::optional<grammar::SyntaxExpectation> first_problem;
  std::optional<SourceRange> announced;
  auto replay_partial = [&] {
    PrefixStream recovery(prefix, stream, scanned_);
    analyze_predictive(recovery, sink, diags, grammar_, impl_->predictive, nullptr,
                       first_problem ? &*first_problem : nullptr, announced);
  };

  std::vector<int> states{0};
  std::vector<StackEntry> symbols;
  TreeNode root;
  bool have_root = false;

  for (;;) {
    const int s = states.back();
    const Token& token = look();
    const auto& cell = impl_->table.action(s, token.kind);

    if (cell.kind == SLRTable::Action::Shift) {
      StackEntry entry;
      entry.terminal = true;
      TreeNode tn;
      tn.kind = TreeNode::Kind::Terminal;
      tn.token = token;
      entry.node = std::move(tn);
      symbols.push_back(std::move(entry));
      states.push_back(cell.value);
      lookahead.reset();
      continue;
    }

    if (cell.kind == SLRTable::Action::Reduce) {
      const auto& prod = impl_->table.productions()[static_cast<std::size_t>(cell.value)];
      const int k = static_cast<int>(prod.rhs.size());  // 已剥离动作符号，k = 符号栈长度
      if (static_cast<int>(symbols.size()) < k) {
        // 栈里符号不够（不该发生），报内部错误。
        throw std::logic_error("SLR 归约栈不足");
      }
      // 弹出 k 个符号，攒成子树（保持 rhs 顺序）。
      std::vector<TreeNode> children;
      children.reserve(static_cast<std::size_t>(k));
      for (int i = 0; i < k; ++i) {
        children.push_back(std::move(symbols[symbols.size() - static_cast<std::size_t>(k) +
                                            static_cast<std::size_t>(i)].node));
      }
      symbols.resize(symbols.size() - static_cast<std::size_t>(k));
      states.resize(states.size() - static_cast<std::size_t>(k));

      // 组装非终结符子树：按**原文法产生式**的 rhs（含动作符号）顺序重排，
      // 终结符/非终结符用弹出来的子树，动作符号用动作节点。
      const auto& orig = grammar_.productions()[static_cast<std::size_t>(prod.original)];
      TreeNode node;
      node.kind = TreeNode::Kind::Nonterminal;
      node.nonterm = prod.lhs;
      node.token = children.empty() ? token : children.front().token;
      std::size_t child_idx = 0;
      for (const grammar::Symbol& sym : orig.rhs) {
        if (sym.kind == grammar::Symbol::Kind::Action) {
          TreeNode act;
          act.kind = TreeNode::Kind::Action;
          act.action = sym.text;
          node.children.push_back(std::move(act));
        } else {
          node.children.push_back(std::move(children[child_idx++]));
        }
      }

      // 归约后 GOTO。
      const int g = impl_->table.goton(states.back(), prod.lhs);
      if (g < 0) {
        throw std::logic_error("SLR GOTO 缺失");
      }
      states.push_back(g);
      StackEntry entry;
      entry.terminal = false;
      entry.nonterm = prod.lhs;
      entry.node = std::move(node);
      symbols.push_back(std::move(entry));
      continue;
    }

    if (cell.kind == SLRTable::Action::Accept) {
      // S' -> Prog·：接受。栈顶应是 Prog 子树。
      if (symbols.size() == 1 && !symbols[0].terminal && symbols[0].nonterm == grammar_.start()) {
        root = std::move(symbols[0].node);
        have_root = true;
      }
      break;
    }

    if (first_problem) {
      replay_partial();
      return;
    }
    auto kernel = impl_->table.expectation(s, grammar_);
    // FOLLOW 可能阻止当前归约，导致同一 ACTION 行同时包含多个后续位置。
    // 用已移进前缀区分这些位置，保留当前语句、条件或表达式的角色。
    auto context = predictive_expectation(grammar_, impl_->predictive, prefix);
    first_problem = context ? std::move(*context) : std::move(kernel);

    // 最近的 Statement GOTO 是语句层的恢复点。找不到时，前缀还不能
    // 构造完整的 LR 树，交给文法驱动的部分事件重放。
    constexpr auto statement = static_cast<std::uint16_t>(NontermId::Statement);
    std::size_t depth = states.size();
    while (depth > 0 && impl_->table.goton(states[depth - 1], statement) < 0) --depth;
    if (depth == 0) {
      replay_partial();
      return;
    }
    const auto actual = token;
    // 取后续单词可能立即产生新的词法诊断。先发布当前语法诊断，
    // 之后在规范事件重放时只补它的 Error 事件。
    diags.report(grammar::syntax_diagnostic(*first_problem, actual));
    announced = actual.range;
    const auto discarded = symbols.size() >= depth
        ? symbols[depth - 1].node.token
        : actual;

    while (!grammar::statement_sync(grammar_, look().kind)) lookahead.reset();
    const int target = impl_->table.goton(states[depth - 1], statement);
    if (impl_->table.action(target, look().kind).kind == SLRTable::Action::Error) {
      replay_partial();
      return;
    }

    // 用一个带错误的 Statement 占位。已移进但被弹出的词不重放。
    // 锚点取该语句的首词，诊断位置仍取原先触发 ACTION 错误的超前词。
    TreeNode missing;
    missing.kind = TreeNode::Kind::Nonterminal;
    missing.nonterm = statement;
    TreeNode marker;
    marker.kind = TreeNode::Kind::Error;
    marker.token = discarded;
    marker.recovery = std::make_shared<SyntaxRecovery>(SyntaxRecovery{actual, *first_problem});
    missing.children.push_back(std::move(marker));
    symbols.resize(depth - 1);
    states.resize(depth);
    StackEntry entry;
    entry.nonterm = statement;
    entry.node = std::move(missing);
    symbols.push_back(std::move(entry));
    states.push_back(target);
  }

  // 树完整才重放。
  if (have_root) {
    grammar::SyntaxErrors errors(sink, diags, announced);
    EventReplayer replayer(sink, errors);
    replayer.replay(root);
  }
}

}  // namespace pl0::parse
