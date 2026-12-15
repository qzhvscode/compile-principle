// src/grammar/grammar.cpp —— 文法文件解析与 FIRST/FOLLOW/SELECT 的实现。
//
// 【FIRST 的算法】
//   对每条产生式 A -> α1 α2 … αn，反复做：
//     FIRST(A) ⊇ FIRST(α1)
//     若 α1 可空，则 FIRST(A) ⊇ FIRST(α2)，依此类推
//   迭代到各 FIRST 集不再变化为止。
//
// 【FOLLOW 的算法】
//   初值：FOLLOW(起始符) = {EOF}，其余为空。
//   对每条产生式 A -> α1 α2 … αn 和每个位置 i（B = αi）：
//     FOLLOW(B) ⊇ FIRST(αi+1 … αn)
//     若 αi+1 … αn 可空，则 FOLLOW(B) ⊇ FOLLOW(A)
//   同样迭代到不再变化。
//
// 【动作符号 @name】
//   在这两套算法里都当成 ε：不消费终结符，也不影响可空性。
//   它的位置只保留在产生式右部里，供事件流按位置发动作。

#include "grammar.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <sstream>

namespace pl0::grammar {

namespace {

std::optional<TokenKind> directive_kind(std::string_view name) {
  using namespace std::string_view_literals;
  constexpr std::array names{
      "Eof"sv, "Error"sv, "Ident"sv, "Integer"sv, "KwProgram"sv, "KwConst"sv,
      "KwVar"sv, "KwProcedure"sv, "KwBegin"sv, "KwEnd"sv, "KwIf"sv, "KwThen"sv,
      "KwElse"sv, "KwWhile"sv, "KwDo"sv, "KwCall"sv, "KwRead"sv, "KwWrite"sv,
      "KwOdd"sv, "Plus"sv, "Minus"sv, "Star"sv, "Slash"sv, "Eq"sv, "Ne"sv,
      "Lt"sv, "Le"sv, "Gt"sv, "Ge"sv, "Assign"sv, "LParen"sv, "RParen"sv,
      "Comma"sv, "Semicolon"sv, "KwInt"sv, "KwVoid"sv, "KwReturn"sv, "LBracket"sv,
      "RBracket"sv, "LBrace"sv, "RBrace"sv,
  };
  static_assert(names.size() == static_cast<std::size_t>(TokenKind::Count_));
  const auto it = std::find(names.begin(), names.end(), name);
  if (it != names.end()) return static_cast<TokenKind>(it - names.begin());
  return token_kind_from_name(name);
}

/// 文法文件里表示空串的几种写法。
bool is_epsilon(const std::string& text) {
  return text.empty() || text == "ε" || text == "eps" || text == "epsilon";
}

std::string trim(const std::string& text) {
  const auto first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return {};
  const auto last = text.find_last_not_of(" \t\r\n");
  return text.substr(first, last - first + 1);
}

/// 去掉行尾注释（# 之后）。
std::string strip_comment(const std::string& line) {
  const auto pos = line.find('#');
  return pos == std::string::npos ? line : line.substr(0, pos);
}

}  // namespace

// ---------------------------------------------------------------------------
// TerminalSet
// ---------------------------------------------------------------------------

void TerminalSet::insert(TokenKind kind) {
  words_.emplace(static_cast<std::uint16_t>(kind), std::string(token_kind_name(kind)));
}

bool TerminalSet::contains(TokenKind kind) const {
  return words_.count(static_cast<std::uint16_t>(kind)) != 0;
}

std::vector<TokenKind> TerminalSet::list() const {
  std::vector<TokenKind> out;
  out.reserve(words_.size());
  for (const auto& [code, name] : words_) {
    (void)name;
    out.push_back(static_cast<TokenKind>(code));
  }
  return out;
}

std::string TerminalSet::to_string() const {
  std::ostringstream out;
  out << '{';
  bool first = true;
  for (const auto& [code, name] : words_) {
    (void)code;
    if (!first) out << ", ";
    first = false;
    out << name;
  }
  out << '}';
  return out.str();
}

// ---------------------------------------------------------------------------
// Grammar
// ---------------------------------------------------------------------------

std::string_view embedded_pl0_grammar() noexcept {
  constexpr std::string_view text =
#include "pl0_grammar_text.inc"
      ;
  return text;
}

bool Grammar::load(const std::string& path, Grammar& out, std::string& error) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    error = "打不开文法文件：" + path;
    return false;
  }

  const std::string text{std::istreambuf_iterator<char>{input}, {}};
  return load_text(text, out, error);
}

bool Grammar::load_text(std::string_view source, Grammar& out, std::string& error) {
  std::istringstream input{std::string{source}};
  // ---- 第一遍：收集左部名单，确定哪些裸名称是非终结符 ----
  std::vector<std::string> lines;
  std::string line;
  while (std::getline(input, line)) lines.push_back(line);

  std::vector<std::string> nonterminals;
  std::vector<std::pair<std::string, std::string>> raw;  // (左部, 右部原文)
  std::vector<std::size_t> raw_lines;
  std::string current_lhs;
  std::map<std::string, TokenKind> aliases;

  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::string text = trim(strip_comment(lines[i]));
    if (text.empty()) continue;
    if (text.starts_with("%terminal ") || text.starts_with("%terminal\t") || text == "%terminal") {
      std::istringstream directive(text);
      std::string command, spelling, name, trailing;
      directive >> command >> spelling >> name;
      const auto kind = directive_kind(name);
      if (!kind || spelling.size() < 3 || spelling.front() != '\'' ||
          spelling.back() != '\'' || (directive >> trailing) ||
          !aliases.emplace(spelling.substr(1, spelling.size() - 2), *kind).second) {
        error = "第 " + std::to_string(i + 1) + " 行：无效或重复的 %terminal 指令";
        return false;
      }
      continue;
    }
    if (text.rfind("%start", 0) == 0) {
      const std::string name = trim(text.substr(6));
      if (name.empty()) {
        error = "第 " + std::to_string(i + 1) + " 行：%start 后面缺少规则名";
        return false;
      }
      // 起始规则稍后按编号取。
      for (const std::string& nt : nonterminals) {
        if (nt == name) {
          current_lhs = name;
          break;
        }
      }
      continue;
    }

    const auto arrow = text.find("->");
    if (arrow == std::string::npos) {
      if (text.rfind('|', 0) == 0 && !current_lhs.empty()) {
        raw.emplace_back(current_lhs, text.substr(1));
        raw_lines.push_back(i + 1);
        continue;
      }
      error = "第 " + std::to_string(i + 1) + " 行：既不是规则也不是续行：" + text;
      return false;
    }

    const std::string lhs = trim(text.substr(0, arrow));
    const std::string rhs = trim(text.substr(arrow + 2));
    if (lhs.empty()) {
      error = "第 " + std::to_string(i + 1) + " 行：左部为空";
      return false;
    }
    if (std::find(nonterminals.begin(), nonterminals.end(), lhs) == nonterminals.end()) {
      nonterminals.push_back(lhs);
    }
    current_lhs = lhs;
    raw.emplace_back(lhs, rhs);
    raw_lines.push_back(i + 1);
  }

  // 起始符：文法的第一条规则的左部就是它（%start 可显式指定）。
  if (raw.empty()) {
    error = "文法没有任何规则";
    return false;
  }

  const auto is_nonterminal = [&](const std::string& name) {
    return std::find(nonterminals.begin(), nonterminals.end(), name) != nonterminals.end();
  };

  const auto terminal = [&](const std::string& spelling) -> std::optional<TokenKind> {
    const auto alias = aliases.find(spelling);
    return alias == aliases.end() ? token_kind_from_name(spelling) : alias->second;
  };

  // ---- 第二遍：切分候选式与符号 ----
  std::vector<Production> productions;
  std::vector<std::string> actions;
  std::map<std::string, std::uint16_t> nonterm_ids;
  for (std::size_t i = 0; i < nonterminals.size(); ++i) {
    nonterm_ids[nonterminals[i]] = static_cast<std::uint16_t>(i + 1);
  }

  for (std::size_t r = 0; r < raw.size(); ++r) {
    const std::string& lhs = raw[r].first;
    const std::string& rhs = raw[r].second;

    // 按 '|' 切成候选式
    std::vector<std::string> alternatives;
    std::string current;
    for (char ch : rhs) {
      if (ch == '|') {
        alternatives.push_back(current);
        current.clear();
      } else {
        current += ch;
      }
    }
    alternatives.push_back(current);

    for (const std::string& alternative : alternatives) {
      Production production;
      production.lhs = nonterm_ids[lhs];
      production.lhsName = lhs;
      production.line = raw_lines[r];
      production.index = productions.size();

      std::istringstream words(alternative);
      std::string word;
      while (words >> word) {
        if (is_epsilon(word)) continue;  // 空产生式：右部为空
        Symbol symbol;
        if (word.front() == '@') {
          symbol.kind = Symbol::Kind::Action;
          symbol.text = word.substr(1);
          if (std::find(actions.begin(), actions.end(), symbol.text) == actions.end()) {
            actions.push_back(symbol.text);
          }
        } else if (word.front() == '\'' && word.back() == '\'' && word.size() >= 2) {
          symbol.kind = Symbol::Kind::Terminal;
          symbol.text = word.substr(1, word.size() - 2);
          const auto kind = terminal(symbol.text);
          if (!kind) {
            error = "第 " + std::to_string(production.line) + " 行：未知终结符 '" + symbol.text + "'";
            return false;
          }
          symbol.id = static_cast<std::uint16_t>(*kind);
        } else if (is_nonterminal(word)) {
          symbol.kind = Symbol::Kind::Nonterminal;
          symbol.text = word;
          symbol.id = nonterm_ids[word];
        } else {
          // 裸名称但不是左部出现过的：只能是词法类别。
          const auto kind = terminal(word);
          if (!kind) {
            error = "第 " + std::to_string(production.line) + " 行：未知符号 '" + word + "'";
            return false;
          }
          symbol.kind = Symbol::Kind::Terminal;
          symbol.text = word;
          symbol.id = static_cast<std::uint16_t>(*kind);
        }
        production.rhs.push_back(symbol);
        if (symbol.kind == Symbol::Kind::Action) production.actions.push_back(symbol.text);
      }
      productions.push_back(std::move(production));
    }
  }

  out.productions_ = std::move(productions);
  out.nonterminals_ = std::move(nonterminals);
  out.actions_ = std::move(actions);
  out.start_ = nonterm_ids[raw.front().first];

  // 文法里出现过的终结符（去重、按种别码升序）。
  std::map<std::uint16_t, TokenKind> used;
  for (const Production& production : out.productions_) {
    for (const Symbol& symbol : production.rhs) {
      if (symbol.kind != Symbol::Kind::Terminal) continue;
      used.emplace(symbol.id, static_cast<TokenKind>(symbol.id));
    }
  }
  out.terminals_.clear();
  for (const auto& [code, kind] : used) {
    (void)code;
    out.terminals_.push_back(kind);
  }

  out.compute_first_follow();
  return true;
}

TerminalSet Grammar::first_of_sequence(const std::vector<Symbol>& symbols, bool* nullable) const {
  TerminalSet result;
  bool still_nullable = true;
  for (const Symbol& symbol : symbols) {
    if (symbol.kind == Symbol::Kind::Action) continue;  // 动作不消费，可空
    if (symbol.kind == Symbol::Kind::Terminal) {
      result.insert(static_cast<TokenKind>(symbol.id));
      still_nullable = false;
      break;
    }
    const TerminalSet& set = first_.at(symbol.id);
    for (TokenKind kind : set.list()) result.insert(kind);
    if (!nullable_.at(symbol.id)) {
      still_nullable = false;
      break;
    }
  }
  if (nullable) *nullable = still_nullable;
  return result;
}

void Grammar::compute_first_follow() {
  const std::size_t count = nonterminals_.size();
  for (std::size_t i = 0; i < count; ++i) {
    first_[static_cast<std::uint16_t>(i + 1)] = TerminalSet{};
    follow_[static_cast<std::uint16_t>(i + 1)] = TerminalSet{};
    nullable_[static_cast<std::uint16_t>(i + 1)] = false;
  }

  // FIRST：迭代到不动点。
  bool changed = true;
  while (changed) {
    changed = false;
    for (const Production& production : productions_) {
      bool rhs_nullable = false;
      const TerminalSet set = first_of_sequence(production.rhs, &rhs_nullable);
      TerminalSet& target = first_[production.lhs];
      const std::size_t before = target.list().size();
      for (TokenKind kind : set.list()) target.insert(kind);
      if (target.list().size() != before) changed = true;

      bool& target_nullable = nullable_[production.lhs];
      if (rhs_nullable && !target_nullable) {
        target_nullable = true;
        changed = true;
      }
    }
  }

  // FOLLOW：迭代到不动点。
  follow_[start_].insert(TokenKind::Eof);
  changed = true;
  while (changed) {
    changed = false;
    for (const Production& production : productions_) {
      for (std::size_t i = 0; i < production.rhs.size(); ++i) {
        const Symbol& symbol = production.rhs[i];
        if (symbol.kind != Symbol::Kind::Nonterminal) continue;

        // 后面那一段的 FIRST
        std::vector<Symbol> tail(production.rhs.begin() + static_cast<std::ptrdiff_t>(i) + 1,
                                 production.rhs.end());
        bool tail_nullable = false;
        const TerminalSet tail_first = first_of_sequence(tail, &tail_nullable);

        TerminalSet& target = follow_[symbol.id];
        const std::size_t before = target.list().size();
        for (TokenKind kind : tail_first.list()) target.insert(kind);
        if (tail_nullable) {
          for (TokenKind kind : follow_[production.lhs].list()) target.insert(kind);
        }
        if (target.list().size() != before) changed = true;
      }
    }
  }
}

const TerminalSet& Grammar::first(std::uint16_t nonterm) const { return first_.at(nonterm); }

const TerminalSet& Grammar::follow(std::uint16_t nonterm) const { return follow_.at(nonterm); }

bool Grammar::nullable(std::uint16_t nonterm) const { return nullable_.at(nonterm); }

bool Grammar::nullable_rhs(const Production& production) const {
  bool rhs_nullable = false;
  first_of_sequence(production.rhs, &rhs_nullable);
  return rhs_nullable;
}

TerminalSet Grammar::select(const Production& production) const {
  bool rhs_nullable = false;
  TerminalSet result = first_of_sequence(production.rhs, &rhs_nullable);
  if (rhs_nullable) {
    for (TokenKind kind : follow_.at(production.lhs).list()) result.insert(kind);
  }
  return result;
}

}  // namespace pl0::grammar
