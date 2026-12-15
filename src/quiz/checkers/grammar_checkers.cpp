// src/quiz/checkers/grammar_checkers.cpp —— 文法核对插件实现。
//
// 只读 grammar/pl0.grammar 解析出的 Grammar 与 LL1Table，按行解析学生答案：
//   FIRST(X) = { a, b, ε } / FOLLOW(X) = { a, $ }（支持 %only 过滤）
//   SELECT(#12) = { ... } / SELECT(A -> α) = { ... }（支持 %only #k）
//   M[X, a] = #k | #m（支持 %rows、%conflicts）
// 同一集合内重复元素去重不判错，只在 explanation 里提示“重复写了 x”。

#include "grammar_checkers.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pl0::quiz {
namespace {

bool is_space(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

std::string_view trim_view(std::string_view text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end && is_space(text[begin])) ++begin;
  while (end > begin && is_space(text[end - 1])) --end;
  return text.substr(begin, end - begin);
}

std::string trim_copy(std::string_view text) { return std::string(trim_view(text)); }

std::string lower_ascii(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (char c : text) {
    out += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
  }
  return out;
}

bool iequals(std::string_view left, std::string_view right) {
  return left.size() == right.size() && lower_ascii(left) == lower_ascii(right);
}

bool ends_with_ascii_case(std::string_view text, std::string_view suffix) {
  return text.size() >= suffix.size() && iequals(text.substr(text.size() - suffix.size()), suffix);
}

std::optional<std::string> environment_value(const char* name) {
#ifdef _MSC_VER
  char* buffer = nullptr;
  std::size_t length = 0;
  if (_dupenv_s(&buffer, &length, name) != 0 || buffer == nullptr) return std::nullopt;
  std::string value(buffer);
  std::free(buffer);
  return value;
#else
  const char* value = std::getenv(name);
  if (value == nullptr) return std::nullopt;
  return std::string(value);
#endif
}

// 保留原始行号（从 1 起），按 \n 切分并去掉行尾 \r，兼容 CRLF。
std::vector<std::string_view> lines_of(std::string_view answer) {
  if (answer.size() >= 3 && static_cast<unsigned char>(answer[0]) == 0xEF &&
      static_cast<unsigned char>(answer[1]) == 0xBB &&
      static_cast<unsigned char>(answer[2]) == 0xBF) {
    answer.remove_prefix(3);
  }
  std::vector<std::string_view> lines;
  std::size_t pos = 0;
  while (true) {
    const auto newline = answer.find('\n', pos);
    const auto end = newline == std::string_view::npos ? answer.size() : newline;
    auto line = answer.substr(pos, end - pos);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    lines.push_back(line);
    if (newline == std::string_view::npos) break;
    pos = newline + 1;
  }
  return lines;
}

bool is_ignored_line(std::string_view trimmed) {
  return trimmed.empty() || trimmed.starts_with('#') || trimmed.starts_with("//");
}

std::vector<std::string_view> split_list_tokens(std::string_view text) {
  std::vector<std::string_view> out;
  std::size_t i = 0;
  while (i < text.size()) {
    while (i < text.size() && (is_space(text[i]) || text[i] == ',')) ++i;
    if (i >= text.size()) break;
    const auto begin = i;
    while (i < text.size() && !is_space(text[i]) && text[i] != ',') ++i;
    out.push_back(text.substr(begin, i - begin));
  }
  return out;
}

std::string_view directive_name(std::string_view trimmed) {
  std::size_t i = 0;
  while (i < trimmed.size() && !is_space(trimmed[i])) ++i;
  return trimmed.substr(0, i);
}

std::string_view directive_rest(std::string_view trimmed) {
  std::size_t i = 0;
  while (i < trimmed.size() && !is_space(trimmed[i])) ++i;
  return trim_view(trimmed.substr(i));
}

std::optional<std::size_t> parse_uint(std::string_view text) {
  text = trim_view(text);
  if (text.empty()) return std::nullopt;
  std::size_t value = 0;
  for (char c : text) {
    if (c < '0' || c > '9') return std::nullopt;
    const auto digit = static_cast<std::size_t>(c - '0');
    if (value > (std::numeric_limits<std::size_t>::max() - digit) / 10) return std::nullopt;
    value = value * 10 + digit;
  }
  return value;
}

std::string join_text(const std::vector<std::string>& items, std::string_view separator) {
  std::string out;
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (i != 0) out += separator;
    out += items[i];
  }
  return out;
}

HandcheckItem make_item(std::string item, CheckStatus status, std::string expected,
                        std::string given, std::string explanation, std::string evidence_key) {
  HandcheckItem out;
  out.item = std::move(item);
  out.status = status;
  out.expected = std::move(expected);
  out.given = std::move(given);
  out.explanation = std::move(explanation);
  out.evidence.push_back(Evidence{"grammar", {std::move(evidence_key)}, {}, {}});
  return out;
}

HandcheckItem format_error(std::size_t line_no, std::string_view raw, const std::string& reason,
                           const char* example) {
  const auto label = "第 " + std::to_string(line_no) + " 行";
  std::string explanation = "格式错误：" + reason + "。正确示例：" + example;
  return make_item(label, CheckStatus::Mismatch, example, trim_copy(raw), std::move(explanation),
                   "line:" + std::to_string(line_no));
}

// ---------------------------------------------------------------------------
// 终结符规范化与集合解析
// ---------------------------------------------------------------------------

struct TermToken {
  enum class Kind { Terminal, Epsilon, Unknown };

  Kind kind = Kind::Unknown;
  TokenKind token = TokenKind::Eof;
  std::string raw;
  std::string display;
};

TermToken normalize_term(std::string_view raw) {
  TermToken out;
  std::string_view value = trim_view(raw);
  if (value.size() >= 2 && value.front() == '\'' && value.back() == '\'') {
    value = value.substr(1, value.size() - 2);
  }
  out.raw = std::string(value);
  if (value.empty() || value == "ε" || iequals(value, "eps") || iequals(value, "epsilon") ||
      value == "@") {
    out.kind = TermToken::Kind::Epsilon;
    out.display = "ε";
    return out;
  }
  if (iequals(value, "IDENT") || iequals(value, "id") || iequals(value, "identifier")) {
    out.kind = TermToken::Kind::Terminal;
    out.token = TokenKind::Ident;
    out.display = "IDENT";
    return out;
  }
  if (iequals(value, "INTEGER") || iequals(value, "num") || iequals(value, "number")) {
    out.kind = TermToken::Kind::Terminal;
    out.token = TokenKind::Integer;
    out.display = "INTEGER";
    return out;
  }
  if (iequals(value, "EOF") || value == "$" || value == "#") {
    out.kind = TermToken::Kind::Terminal;
    out.token = TokenKind::Eof;
    out.display = "EOF";
    return out;
  }
  if (const auto kind = token_kind_from_name(value)) {
    out.kind = TermToken::Kind::Terminal;
    out.token = *kind;
    out.display = std::string(token_kind_name(*kind));
    return out;
  }
  out.kind = TermToken::Kind::Unknown;
  out.display = std::string(value);
  return out;
}

struct SetParse {
  bool valid = true;
  std::string error;
  bool epsilon = false;
  std::vector<TokenKind> tokens;        // 按种别码升序、去重
  std::vector<std::string> duplicates;  // 规范化显示名
  std::vector<std::string> unknown;     // 未知终结符
};

SetParse parse_set(std::string_view content) {
  SetParse result;
  bool seen_epsilon = false;
  std::set<TokenKind> seen_tokens;
  std::set<std::string> seen_unknown;
  std::size_t i = 0;
  const std::size_t n = content.size();
  while (i < n) {
    while (i < n && (is_space(content[i]) || content[i] == ',')) ++i;
    if (i >= n) break;
    std::string_view raw;
    if (content[i] == '\'') {
      const auto close = content.find('\'', i + 1);
      if (close == std::string_view::npos) {
        result.valid = false;
        result.error = "单引号未闭合";
        return result;
      }
      raw = content.substr(i, close - i + 1);
      i = close + 1;
      if (i < n && !is_space(content[i]) && content[i] != ',') {
        result.valid = false;
        result.error = "单引号后缺少分隔符";
        return result;
      }
    } else {
      const auto begin = i;
      while (i < n && !is_space(content[i]) && content[i] != ',') ++i;
      raw = content.substr(begin, i - begin);
    }
    const TermToken token = normalize_term(raw);
    switch (token.kind) {
      case TermToken::Kind::Epsilon:
        if (seen_epsilon) result.duplicates.push_back("ε");
        seen_epsilon = true;
        break;
      case TermToken::Kind::Terminal:
        if (!seen_tokens.insert(token.token).second) result.duplicates.push_back(token.display);
        break;
      case TermToken::Kind::Unknown:
        if (seen_unknown.insert(token.display).second) result.unknown.push_back(token.display);
        break;
    }
  }
  result.epsilon = seen_epsilon;
  result.tokens.assign(seen_tokens.begin(), seen_tokens.end());
  return result;
}

struct PayloadParse {
  bool valid = true;
  std::string error;
  SetParse set;
};

// 解析等号后的集合：花括号可省；写了花括号则必须首尾配对且内部不得再出现花括号。
PayloadParse parse_set_payload(std::string_view rest) {
  PayloadParse out;
  rest = trim_view(rest);
  if (rest.empty()) {
    out.valid = false;
    out.error = "等号后缺少集合";
    return out;
  }
  std::string_view body = rest;
  if (rest.front() == '{') {
    if (rest.back() != '}') {
      out.valid = false;
      out.error = "花括号未闭合";
      return out;
    }
    body = rest.substr(1, rest.size() - 2);
    if (body.find_first_of("{}") != std::string_view::npos) {
      out.valid = false;
      out.error = "花括号位置不正确";
      return out;
    }
  } else if (rest.find_first_of("{}") != std::string_view::npos) {
    out.valid = false;
    out.error = "花括号位置不正确";
    return out;
  }
  out.set = parse_set(body);
  if (!out.set.valid) {
    out.valid = false;
    out.error = out.set.error;
  }
  return out;
}

std::string token_display(TokenKind kind) {
  if (kind == TokenKind::Comma) return "','";
  return std::string(token_kind_name(kind));
}

std::string render_set(const std::vector<TokenKind>& tokens, bool epsilon) {
  if (tokens.empty() && !epsilon) return "{}";
  std::string out = "{";
  bool any = false;
  for (TokenKind kind : tokens) {
    if (any) out += ", ";
    out += token_display(kind);
    any = true;
  }
  if (epsilon) {
    if (any) out += ", ";
    out += "ε";
  }
  out += "}";
  return out;
}

struct SetDiff {
  bool equal = true;
  std::vector<std::string> missing;
  std::vector<std::string> extra;
  bool epsilon_missing = false;
  bool epsilon_extra = false;
  bool missing_terminal = false;
};

SetDiff compare_sets(const std::vector<TokenKind>& expected, bool expected_epsilon,
                     const SetParse& given) {
  SetDiff diff;
  for (TokenKind kind : expected) {
    if (std::find(given.tokens.begin(), given.tokens.end(), kind) == given.tokens.end()) {
      diff.missing.push_back(token_display(kind));
      diff.missing_terminal = true;
    }
  }
  for (TokenKind kind : given.tokens) {
    if (std::find(expected.begin(), expected.end(), kind) == expected.end()) {
      diff.extra.push_back(token_display(kind));
    }
  }
  if (expected_epsilon && !given.epsilon) {
    diff.missing.push_back("ε");
    diff.epsilon_missing = true;
  }
  if (!expected_epsilon && given.epsilon) {
    diff.extra.push_back("ε");
    diff.epsilon_extra = true;
  }
  diff.equal = diff.missing.empty() && diff.extra.empty();
  return diff;
}

std::string describe_diff(const SetDiff& diff) {
  std::string out;
  if (!diff.missing.empty()) out += "缺少 " + join_text(diff.missing, "、");
  if (!diff.extra.empty()) {
    if (!out.empty()) out += "；";
    out += "多写了 " + join_text(diff.extra, "、");
  }
  return out;
}

void append_duplicate_hint(std::string& explanation, const std::vector<std::string>& duplicates) {
  if (duplicates.empty()) return;
  if (!explanation.empty() && !explanation.ends_with("。")) explanation += "。";
  explanation += "重复写了 " + join_text(duplicates, "、") + "。";
}

constexpr const char* kFirstPrinciple =
    "FIRST(X) 由 X 各候选式右部首符号计算；前缀可空时继续看下一个符号，X 可推出空串时须计入 ε。";
constexpr const char* kFollowPrinciple =
    "FOLLOW(A) 含可能紧跟在 A 后面的终结符：先并入右部中 A 之后符号串的 FIRST，"
    "该串可空时再并入 FOLLOW(左部)；起始符含 EOF（可写作 $ 或 #），FOLLOW 不含 ε。";
constexpr const char* kSelectPrinciple =
    "SELECT(A→α) = FIRST(α) ∪（α 可空时 FOLLOW(A)）；SELECT 集不含 ε。";
constexpr const char* kDanglingElseHint =
    "悬空 else 冲突：两条候选都在这一格，教材按‘else 与最近的 then 配对’优先选带 else 的候选。";

// ---------------------------------------------------------------------------
// 产生式右部匹配（忽略 @动作，规范化 ε 与空白）
// ---------------------------------------------------------------------------

std::string production_key(const std::string& name) { return "N:" + name; }
std::string terminal_key(TokenKind kind) {
  return "T:" + std::string(token_kind_name(kind));
}

std::optional<std::uint16_t> find_nonterminal(const grammar::Grammar& g, std::string_view name) {
  const auto& names = g.nonterminals();
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (names[i] == name) return static_cast<std::uint16_t>(i + 1);
  }
  return std::nullopt;
}

bool tokenize_rhs(std::string_view text, const grammar::Grammar& g,
                  std::vector<std::string>& keys, std::string& error) {
  std::size_t i = 0;
  const std::size_t n = text.size();
  while (i < n) {
    while (i < n && is_space(text[i])) ++i;
    if (i >= n) break;
    std::string_view raw;
    if (text[i] == '\'') {
      const auto close = text.find('\'', i + 1);
      if (close == std::string_view::npos) {
        error = "产生式右部的单引号未闭合";
        return false;
      }
      raw = text.substr(i, close - i + 1);
      i = close + 1;
      if (i < n && !is_space(text[i])) {
        error = "引号终结符后缺少空白";
        return false;
      }
    } else {
      const auto begin = i;
      while (i < n && !is_space(text[i])) ++i;
      raw = text.substr(begin, i - begin);
    }
    if (raw.empty()) continue;
    if (raw.front() == '@') {
      if (raw.size() > 1) continue;  // @动作 不参与匹配
      continue;                      // 单独的 @ 视作 ε
    }
    const TermToken token = normalize_term(raw);
    if (token.kind == TermToken::Kind::Epsilon) continue;
    if (token.kind == TermToken::Kind::Terminal) {
      keys.push_back(terminal_key(token.token));
      continue;
    }
    if (find_nonterminal(g, raw).has_value()) {
      keys.push_back(production_key(std::string(raw)));
      continue;
    }
    keys.push_back("U:" + std::string(raw));
  }
  return true;
}

std::vector<std::string> production_keys(const grammar::Production& production) {
  std::vector<std::string> keys;
  for (const grammar::Symbol& symbol : production.rhs) {
    switch (symbol.kind) {
      case grammar::Symbol::Kind::Terminal:
        keys.push_back(terminal_key(static_cast<TokenKind>(symbol.id)));
        break;
      case grammar::Symbol::Kind::Nonterminal:
        keys.push_back(production_key(symbol.text));
        break;
      case grammar::Symbol::Kind::Action:
        break;
    }
  }
  return keys;
}

struct ProductionMatch {
  bool syntax_ok = true;
  std::string error;
  std::vector<std::size_t> matches;
};

ProductionMatch match_production_text(std::string_view text, const grammar::Grammar& g) {
  ProductionMatch out;
  const auto arrow = text.find("->");
  if (arrow == std::string_view::npos) {
    out.syntax_ok = false;
    out.error = "产生式缺少 ->";
    return out;
  }
  const auto lhs = trim_view(text.substr(0, arrow));
  const auto rhs_text = trim_view(text.substr(arrow + 2));
  if (lhs.empty()) {
    out.syntax_ok = false;
    out.error = "产生式左部为空";
    return out;
  }
  std::vector<std::string> keys;
  if (!tokenize_rhs(rhs_text, g, keys, out.error)) {
    out.syntax_ok = false;
    return out;
  }
  for (const grammar::Production& production : g.productions()) {
    if (production.lhsName != lhs) continue;
    if (production_keys(production) == keys) out.matches.push_back(production.index);
  }
  return out;
}

// ---------------------------------------------------------------------------
// first_follow
// ---------------------------------------------------------------------------

struct SetAnswer {
  std::string raw;
  SetParse set;
};

bool match_keyword(std::string_view line, std::string_view word, std::size_t& after) {
  if (line.size() < word.size() || !iequals(line.substr(0, word.size()), word)) return false;
  if (line.size() > word.size()) {
    const char next = line[word.size()];
    const bool name_char = (next >= 'A' && next <= 'Z') || (next >= 'a' && next <= 'z') ||
                           (next >= '0' && next <= '9') || next == '_';
    if (name_char) return false;
  }
  after = word.size();
  return true;
}

std::optional<std::size_t> find_closing_paren(std::string_view text, std::size_t open_pos) {
  bool quoted = false;
  for (std::size_t i = open_pos + 1; i < text.size(); ++i) {
    if (text[i] == '\'') {
      quoted = !quoted;
    } else if (text[i] == ')' && !quoted) {
      return i;
    }
  }
  return std::nullopt;
}

struct OnlyFilter {
  bool active = false;
  bool kind_first = false;
  bool kind_follow = false;
  bool has_names = false;
  bool select_none = false;
  std::set<std::string> names;

  bool allows(const std::string& name, bool is_follow) const {
    if (!active) return true;
    if (select_none) return false;
    if (has_names && !names.contains(name)) return false;
    if (kind_first != kind_follow) return is_follow ? kind_follow : kind_first;
    return true;
  }
};

void apply_first_follow_only(std::string_view rest, const grammar::Grammar& g, OnlyFilter& filter,
                             std::size_t line_no, std::string_view raw,
                             std::vector<HandcheckItem>& extras) {
  const auto tokens = split_list_tokens(rest);
  filter = OnlyFilter{};
  filter.active = true;
  if (tokens.empty()) {
    filter.select_none = true;
    extras.push_back(format_error(line_no, raw, "%only 后缺少过滤条件（如 FIRST、FOLLOW 或 Block, Exp）",
                                  "FIRST(Block) = {const, var, procedure, begin}"));
    return;
  }
  bool recognized = false;
  for (const std::string_view token : tokens) {
    if (iequals(token, "FIRST")) {
      filter.kind_first = true;
      recognized = true;
    } else if (iequals(token, "FOLLOW")) {
      filter.kind_follow = true;
      recognized = true;
    } else if (find_nonterminal(g, token).has_value()) {
      filter.has_names = true;
      filter.names.insert(std::string(token));
      recognized = true;
    } else {
      extras.push_back(make_item("%only", CheckStatus::Extra, "", trim_copy(raw),
                                 "未知非终结符 " + std::string(token) + "，%only 只接受 FIRST、FOLLOW 或文法中的非终结符。",
                                 "only"));
    }
  }
  if (!recognized) filter.select_none = true;
}

HandcheckReport run_first_follow_check(std::string_view answer, const grammar::Grammar& g) {
  HandcheckReport report{};
  report.profile = Profile::Basic;
  OnlyFilter filter;
  std::map<std::pair<std::string, bool>, SetAnswer> answers;  // (非终结符名, 是否 FOLLOW)
  std::vector<HandcheckItem> extras;
  const auto lines = lines_of(answer);
  static constexpr const char* kExample = "FIRST(Block) = {const, var, procedure, begin}";

  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::size_t line_no = i + 1;
    const auto raw = trim_view(lines[i]);
    if (is_ignored_line(raw)) continue;
    if (raw.front() == '%') {
      const auto name = directive_name(raw);
      if (iequals(name, "%only")) {
        apply_first_follow_only(directive_rest(raw), g, filter, line_no, raw, extras);
      } else {
        extras.push_back(format_error(line_no, raw, "first_follow 只支持 %only 指令", kExample));
      }
      continue;
    }
    std::size_t pos = 0;
    bool is_follow = false;
    if (match_keyword(raw, "FIRST", pos)) {
      is_follow = false;
    } else if (match_keyword(raw, "FOLLOW", pos)) {
      is_follow = true;
    } else {
      extras.push_back(format_error(line_no, raw, "每行应以 FIRST 或 FOLLOW 开头", kExample));
      continue;
    }
    while (pos < raw.size() && is_space(raw[pos])) ++pos;
    std::string name;
    if (pos < raw.size() && raw[pos] == '(') {
      const auto close = raw.find(')', pos + 1);
      if (close == std::string_view::npos) {
        extras.push_back(format_error(line_no, raw, "缺少右括号 )", kExample));
        continue;
      }
      name = trim_copy(raw.substr(pos + 1, close - pos - 1));
      pos = close + 1;
      while (pos < raw.size() && is_space(raw[pos])) ++pos;
      if (pos >= raw.size() || raw[pos] != '=') {
        extras.push_back(format_error(line_no, raw, "右括号后缺少 =", kExample));
        continue;
      }
      ++pos;
    } else {
      const auto begin = pos;
      while (pos < raw.size() && !is_space(raw[pos]) && raw[pos] != ':' && raw[pos] != '=') ++pos;
      name = trim_copy(raw.substr(begin, pos - begin));
      while (pos < raw.size() && is_space(raw[pos])) ++pos;
      if (pos >= raw.size() || (raw[pos] != ':' && raw[pos] != '=')) {
        extras.push_back(format_error(line_no, raw, "简写形式应为 FIRST X: a b", kExample));
        continue;
      }
      ++pos;
    }
    if (name.empty()) {
      extras.push_back(format_error(line_no, raw, "缺少非终结符名", kExample));
      continue;
    }
    const auto label = std::string(is_follow ? "FOLLOW(" : "FIRST(") + name + ")";
    const auto payload = parse_set_payload(raw.substr(pos));
    if (!payload.valid) {
      extras.push_back(format_error(line_no, raw, payload.error, kExample));
      continue;
    }
    if (!find_nonterminal(g, name).has_value()) {
      extras.push_back(make_item(label, CheckStatus::Extra, "", trim_copy(raw),
                                 "未知非终结符 " + name + "（非终结符名区分大小写，须与文法一致）。",
                                 std::string(is_follow ? "follow:" : "first:") + name));
      continue;
    }
    const auto key = std::make_pair(name, is_follow);
    if (answers.contains(key)) {
      extras.push_back(make_item(label, CheckStatus::Extra, "", trim_copy(raw),
                                 "重复作答：同一项写了多行，以第一次作答为准。",
                                 std::string(is_follow ? "follow:" : "first:") + name));
      continue;
    }
    answers.emplace(key, SetAnswer{trim_copy(raw), payload.set});
  }

  const auto& names = g.nonterminals();
  for (int pass = 0; pass < 2; ++pass) {
    const bool is_follow = pass == 1;
    for (std::size_t i = 0; i < names.size(); ++i) {
      const std::string& name = names[i];
      if (!filter.allows(name, is_follow)) continue;
      const auto id = static_cast<std::uint16_t>(i + 1);
      const auto label = std::string(is_follow ? "FOLLOW(" : "FIRST(") + name + ")";
      const auto key_name = std::string(is_follow ? "follow:" : "first:") + name;
      std::vector<TokenKind> expected_tokens;
      bool expected_epsilon = false;
      if (is_follow) {
        expected_tokens = g.follow(id).list();
      } else {
        expected_tokens = g.first(id).list();
        expected_epsilon = g.nullable(id);
      }
      const std::string expected_text = render_set(expected_tokens, expected_epsilon);
      const auto found = answers.find({name, is_follow});
      if (found == answers.end()) {
        std::string explanation = std::string("未作答：应写出 ") + (is_follow ? "FOLLOW" : "FIRST") +
                                  "(" + name + ") = " + expected_text + "。" +
                                  (is_follow ? kFollowPrinciple : kFirstPrinciple);
        report.items.push_back(make_item(label, CheckStatus::Missing, expected_text, "",
                                         std::move(explanation), key_name));
        continue;
      }
      const SetAnswer& given = found->second;
      if (!given.set.unknown.empty()) {
        report.items.push_back(make_item(
            label, CheckStatus::Extra, "", given.raw,
            "未知终结符：" + join_text(given.set.unknown, "、") + "，无法比对集合。", key_name));
        continue;
      }
      const SetDiff diff = compare_sets(expected_tokens, expected_epsilon, given.set);
      std::string explanation;
      if (diff.equal) {
        explanation = "集合一致。";
      } else {
        explanation = describe_diff(diff) + "。";
        if (!is_follow && diff.epsilon_missing) {
          explanation += "该非终结符可空，FIRST 集应含 ε。";
        }
        if (is_follow && diff.epsilon_extra) {
          explanation += "FOLLOW 集不含 ε；FOLLOW 只含可能紧跟在非终结符之后的终结符（含 EOF）。";
        } else {
          explanation += is_follow ? kFollowPrinciple : kFirstPrinciple;
        }
      }
      append_duplicate_hint(explanation, given.set.duplicates);
      report.items.push_back(make_item(label, diff.equal ? CheckStatus::Ok : CheckStatus::Mismatch,
                                       expected_text, given.raw, std::move(explanation), key_name));
    }
  }
  for (auto& extra : extras) report.items.push_back(std::move(extra));
  return report;
}

// ---------------------------------------------------------------------------
// select
// ---------------------------------------------------------------------------

struct SelectAnswer {
  std::string raw;
  SetParse set;
};

HandcheckReport run_select_check(std::string_view answer, const grammar::Grammar& g) {
  HandcheckReport report{};
  report.profile = Profile::Basic;
  const std::size_t production_count = g.productions().size();
  std::map<std::size_t, SelectAnswer> answers;
  std::vector<HandcheckItem> extras;
  bool only_active = false;
  bool only_select_none = false;
  std::set<std::size_t> only_ids;
  const auto lines = lines_of(answer);
  static constexpr const char* kExample = "SELECT(#12) = {else}";

  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::size_t line_no = i + 1;
    const auto raw = trim_view(lines[i]);
    if (is_ignored_line(raw)) continue;
    if (raw.front() == '%') {
      const auto name = directive_name(raw);
      if (!iequals(name, "%only")) {
        extras.push_back(format_error(line_no, raw, "select 只支持 %only 指令", kExample));
        continue;
      }
      const auto tokens = split_list_tokens(directive_rest(raw));
      only_active = true;
      only_ids.clear();
      only_select_none = false;
      if (tokens.empty()) {
        only_select_none = true;
        extras.push_back(format_error(line_no, raw, "%only 后缺少产生式编号（如 #3, #12）", kExample));
        continue;
      }
      for (const std::string_view token : tokens) {
        std::optional<std::size_t> number;
        if (token.size() > 1 && token.front() == '#') number = parse_uint(token.substr(1));
        if (!number) {
          extras.push_back(format_error(line_no, raw, "%only 后应写 #编号", kExample));
          continue;
        }
        if (*number == 0 || *number > production_count) {
          extras.push_back(make_item("%only", CheckStatus::Extra, "", trim_copy(raw),
                                     "产生式编号 #" + std::to_string(*number) + " 越界（有效范围 1–" +
                                         std::to_string(production_count) + "）。",
                                     "only"));
          continue;
        }
        only_ids.insert(*number - 1);
      }
      if (only_ids.empty()) only_select_none = true;
      continue;
    }
    std::size_t pos = 0;
    if (!match_keyword(raw, "SELECT", pos)) {
      extras.push_back(format_error(line_no, raw, "每行应以 SELECT 开头", kExample));
      continue;
    }
    while (pos < raw.size() && is_space(raw[pos])) ++pos;
    if (pos >= raw.size() || raw[pos] != '(') {
      extras.push_back(format_error(line_no, raw, "SELECT 后缺少左括号 (", kExample));
      continue;
    }
    const auto close = find_closing_paren(raw, pos);
    if (!close) {
      extras.push_back(format_error(line_no, raw, "缺少右括号 ) 或单引号未闭合", kExample));
      continue;
    }
    const auto inner = trim_view(raw.substr(pos + 1, *close - pos - 1));
    pos = *close + 1;
    while (pos < raw.size() && is_space(raw[pos])) ++pos;
    if (pos >= raw.size() || raw[pos] != '=') {
      extras.push_back(format_error(line_no, raw, "右括号后缺少 =", kExample));
      continue;
    }
    ++pos;
    const auto payload = parse_set_payload(raw.substr(pos));
    if (!payload.valid) {
      extras.push_back(format_error(line_no, raw, payload.error, kExample));
      continue;
    }
    if (inner.empty()) {
      extras.push_back(format_error(line_no, raw, "SELECT 后缺少产生式编号或产生式", kExample));
      continue;
    }
    std::size_t production_index = 0;
    if (inner.front() == '#') {
      const auto number = parse_uint(inner.substr(1));
      if (!number) {
        extras.push_back(format_error(line_no, raw, "# 后应为正整数编号", kExample));
        continue;
      }
      if (*number == 0 || *number > production_count) {
        extras.push_back(make_item("SELECT(#" + std::to_string(*number) + ")", CheckStatus::Extra,
                                   "", trim_copy(raw),
                                   "产生式编号 #" + std::to_string(*number) + " 越界（有效范围 1–" +
                                       std::to_string(production_count) + "）。",
                                   "select:#" + std::to_string(*number)));
        continue;
      }
      production_index = *number - 1;
    } else {
      const auto matched = match_production_text(inner, g);
      if (!matched.syntax_ok) {
        extras.push_back(format_error(line_no, raw, matched.error, kExample));
        continue;
      }
      if (matched.matches.size() != 1) {
        const auto label = "SELECT(" + std::string(inner) + ")";
        const std::string reason =
            matched.matches.empty()
                ? "找不到与该右部匹配的产生式（按右部匹配时忽略 @动作，须与文法中的产生式一致）。"
                : "右部匹配到多条产生式（共 " + std::to_string(matched.matches.size()) +
                      " 条），请改用 #编号 作答。";
        extras.push_back(make_item(label, CheckStatus::Extra, "", trim_copy(raw), reason,
                                   "select:" + trim_copy(inner)));
        continue;
      }
      production_index = matched.matches.front();
    }
    const auto label = "SELECT(#" + std::to_string(production_index + 1) + ")";
    const auto key_name = "select:#" + std::to_string(production_index + 1);
    if (answers.contains(production_index)) {
      extras.push_back(make_item(label, CheckStatus::Extra, "", trim_copy(raw),
                                 "重复作答：同一产生式写了多行，以第一次作答为准。", key_name));
      continue;
    }
    answers.emplace(production_index, SelectAnswer{trim_copy(raw), payload.set});
  }

  for (const grammar::Production& production : g.productions()) {
    if (only_active && (only_select_none || !only_ids.contains(production.index))) continue;
    const std::size_t number = production.index + 1;
    const auto label = "SELECT(#" + std::to_string(number) + ")";
    const auto key_name = "select:#" + std::to_string(number);
    const std::vector<TokenKind> expected_tokens = g.select(production).list();
    const std::string expected_text = render_set(expected_tokens, false);
    const auto found = answers.find(production.index);
    if (found == answers.end()) {
      const std::string explanation =
          "未作答：应写出 " + label + " = " + expected_text + "。" + kSelectPrinciple;
      report.items.push_back(make_item(label, CheckStatus::Missing, expected_text, "",
                                       explanation, key_name));
      continue;
    }
    const SelectAnswer& given = found->second;
    if (!given.set.unknown.empty()) {
      report.items.push_back(make_item(
          label, CheckStatus::Extra, "", given.raw,
          "未知终结符：" + join_text(given.set.unknown, "、") + "，无法比对集合。", key_name));
      continue;
    }
    const SetDiff diff = compare_sets(expected_tokens, false, given.set);
    std::string explanation;
    if (diff.equal) {
      explanation = "集合一致。";
    } else {
      explanation = describe_diff(diff) + "。";
      if (diff.epsilon_extra) explanation += "SELECT 集不含 ε。";
      explanation += kSelectPrinciple;
      if (g.nullable_rhs(production) && diff.missing_terminal) {
        explanation += "右部可空，应并入 FOLLOW(左部)。";
      }
    }
    append_duplicate_hint(explanation, given.set.duplicates);
    report.items.push_back(make_item(label, diff.equal ? CheckStatus::Ok : CheckStatus::Mismatch,
                                     expected_text, given.raw, std::move(explanation), key_name));
  }
  for (auto& extra : extras) report.items.push_back(std::move(extra));
  return report;
}

// ---------------------------------------------------------------------------
// ll1_table
// ---------------------------------------------------------------------------

std::string_view strip_conflict_note(std::string_view text) {
  text = trim_view(text);
  static constexpr std::string_view kFullWidth = "（冲突）";
  static constexpr std::string_view kHalfWidth = "(冲突)";
  if (text.size() >= kFullWidth.size() && text.substr(text.size() - kFullWidth.size()) == kFullWidth) {
    text = trim_view(text.substr(0, text.size() - kFullWidth.size()));
  } else if (text.size() >= kHalfWidth.size() &&
             text.substr(text.size() - kHalfWidth.size()) == kHalfWidth) {
    text = trim_view(text.substr(0, text.size() - kHalfWidth.size()));
  } else if (ends_with_ascii_case(text, "conflict")) {
    text = trim_view(text.substr(0, text.size() - std::string_view("conflict").size()));
  }
  return text;
}

bool split_candidates(std::string_view text, std::vector<std::string_view>& out) {
  bool quoted = false;
  std::size_t begin = 0;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\'') {
      quoted = !quoted;
    } else if (text[i] == '|' && !quoted) {
      out.push_back(trim_view(text.substr(begin, i - begin)));
      begin = i + 1;
    }
  }
  if (quoted) return false;
  out.push_back(trim_view(text.substr(begin)));
  return true;
}

struct Ll1Answer {
  std::string raw;
  std::string label;
  std::string evidence_key;
  std::vector<int> candidates;  // 0 起产生式下标，升序去重
  std::vector<std::string> duplicates;
};

struct ConflictsAnswer {
  std::size_t line_no = 0;
  std::string raw;
  std::size_t value = 0;
};

std::vector<int> cell_candidates(const grammar::LL1Table& table, std::uint16_t nonterm,
                                 TokenKind lookahead, bool& conflict_cell) {
  conflict_cell = false;
  std::set<int> values;
  const int chosen = table.entry(nonterm, lookahead);
  if (chosen >= 0) values.insert(chosen);
  for (const grammar::Conflict& conflict : table.conflicts()) {
    if (conflict.nonterm == nonterm && conflict.lookahead == lookahead) {
      conflict_cell = true;
      if (conflict.first >= 0) values.insert(conflict.first);
      if (conflict.second >= 0) values.insert(conflict.second);
    }
  }
  return std::vector<int>(values.begin(), values.end());
}

std::string candidate_numbers(const std::vector<int>& values) {
  std::vector<std::string> parts;
  parts.reserve(values.size());
  for (int value : values) parts.push_back("#" + std::to_string(value + 1));
  return join_text(parts, " | ");
}

HandcheckReport run_ll1_table_check(std::string_view answer, const grammar::Grammar& g) {
  HandcheckReport report{};
  report.profile = Profile::Basic;
  grammar::LL1Table table;
  grammar::LL1Table::build(g, table);
  const std::size_t production_count = g.productions().size();
  const auto& names = g.nonterminals();
  const auto& terminals = table.terminals();

  std::map<std::pair<std::uint16_t, std::uint16_t>, Ll1Answer> answers;
  std::vector<HandcheckItem> extras;
  std::vector<HandcheckItem> empty_cell_extras;
  bool rows_active = false;
  std::set<std::uint16_t> rows_filter;
  std::optional<ConflictsAnswer> conflicts_answer;
  const auto lines = lines_of(answer);
  static constexpr const char* kExample = "M[Block, const] = #2";

  const auto label_for = [&](std::string_view nt, std::string_view term) {
    return "M[" + std::string(nt) + ", " + std::string(term) + "]";
  };

  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::size_t line_no = i + 1;
    const auto raw = trim_view(lines[i]);
    if (is_ignored_line(raw)) continue;
    if (raw.front() == '%') {
      const auto name = directive_name(raw);
      const auto rest = directive_rest(raw);
      if (iequals(name, "%rows")) {
        const auto tokens = split_list_tokens(rest);
        rows_active = true;
        rows_filter.clear();
        if (tokens.empty()) {
          extras.push_back(format_error(line_no, raw, "%rows 后缺少非终结符名（如 Statement, ElseOpt）",
                                        kExample));
          continue;
        }
        for (const std::string_view token : tokens) {
          if (const auto id = find_nonterminal(g, token)) {
            rows_filter.insert(*id);
          } else {
            extras.push_back(make_item("%rows", CheckStatus::Extra, "", trim_copy(raw),
                                       "未知非终结符 " + std::string(token) + "，%rows 只接受文法中的非终结符。",
                                       "rows"));
          }
        }
      } else if (iequals(name, "%conflicts")) {
        std::string_view value_text = trim_view(rest);
        if (!value_text.empty() && (value_text.front() == '=' || value_text.front() == ':')) {
          value_text = trim_view(value_text.substr(1));
        }
        const auto number = parse_uint(value_text);
        if (!number) {
          extras.push_back(
              format_error(line_no, raw, "%conflicts 后应为非负整数（如 %conflicts 1）", kExample));
          continue;
        }
        if (conflicts_answer.has_value()) {
          extras.push_back(make_item("冲突数", CheckStatus::Extra, "", trim_copy(raw),
                                     "重复作答：冲突数只写一次，以第一次作答为准。", "ll1:conflicts"));
          continue;
        }
        conflicts_answer = ConflictsAnswer{line_no, trim_copy(raw), *number};
      } else {
        extras.push_back(format_error(line_no, raw, "ll1_table 只支持 %rows 与 %conflicts 指令", kExample));
      }
      continue;
    }
    std::size_t pos = 0;
    if (!match_keyword(raw, "M", pos)) {
      extras.push_back(format_error(line_no, raw, "每行应以 M[X, a] = ... 开头", kExample));
      continue;
    }
    while (pos < raw.size() && is_space(raw[pos])) ++pos;
    if (pos >= raw.size() || raw[pos] != '[') {
      extras.push_back(format_error(line_no, raw, "M 后缺少左方括号 [", kExample));
      continue;
    }
    const auto close = raw.find(']', pos + 1);
    if (close == std::string_view::npos) {
      extras.push_back(format_error(line_no, raw, "缺少右方括号 ]", kExample));
      continue;
    }
    const auto inside = raw.substr(pos + 1, close - pos - 1);
    const auto comma = inside.find(',');
    if (comma == std::string_view::npos) {
      extras.push_back(format_error(line_no, raw, "方括号内应为 X, a 两个字段", kExample));
      continue;
    }
    const auto nt_text = trim_view(inside.substr(0, comma));
    const auto term_text = trim_view(inside.substr(comma + 1));
    if (nt_text.empty() || term_text.empty()) {
      extras.push_back(format_error(line_no, raw, "方括号内应为 X, a 两个字段", kExample));
      continue;
    }
    pos = close + 1;
    while (pos < raw.size() && is_space(raw[pos])) ++pos;
    if (pos >= raw.size() || raw[pos] != '=') {
      extras.push_back(format_error(line_no, raw, "右方括号后缺少 =", kExample));
      continue;
    }
    ++pos;
    const auto nt_id = find_nonterminal(g, nt_text);
    const TermToken term = normalize_term(term_text);
    if (!nt_id) {
      extras.push_back(make_item(label_for(nt_text, term.display), CheckStatus::Extra, "",
                                 trim_copy(raw),
                                 "未知非终结符 " + std::string(nt_text) +
                                     "（非终结符名区分大小写，须与文法一致）。",
                                 "ll1:" + std::string(nt_text) + "," + term.display));
      continue;
    }
    if (term.kind != TermToken::Kind::Terminal) {
      extras.push_back(make_item(label_for(nt_text, term.display), CheckStatus::Extra, "",
                                 trim_copy(raw),
                                 "未知终结符 " + term.display + "，无法定位预测分析表的列。",
                                 "ll1:" + std::string(nt_text) + "," + term.display));
      continue;
    }
    const auto label = label_for(nt_text, term.display);
    const auto key_name = "ll1:" + std::string(nt_text) + "," + term.display;
    std::string_view rhs_text = strip_conflict_note(raw.substr(pos));
    if (rhs_text.empty()) {
      extras.push_back(format_error(line_no, raw, "等号后缺少产生式编号或产生式", kExample));
      continue;
    }
    std::vector<std::string_view> parts;
    if (!split_candidates(rhs_text, parts) || parts.empty()) {
      extras.push_back(format_error(line_no, raw, "候选产生式的单引号未闭合", kExample));
      continue;
    }
    bool part_ok = true;
    std::vector<int> candidates;
    for (const std::string_view part : parts) {
      if (part.empty()) {
        extras.push_back(format_error(line_no, raw, "| 两侧都应有候选产生式", kExample));
        part_ok = false;
        break;
      }
      if (part.front() == '#') {
        const auto number = parse_uint(part.substr(1));
        if (!number) {
          extras.push_back(format_error(line_no, raw, "# 后应为正整数编号", kExample));
          part_ok = false;
          break;
        }
        if (*number == 0 || *number > production_count) {
          extras.push_back(make_item(label, CheckStatus::Extra, "", trim_copy(raw),
                                     "产生式编号 #" + std::to_string(*number) + " 越界（有效范围 1–" +
                                         std::to_string(production_count) + "）。",
                                     key_name));
          part_ok = false;
          break;
        }
        candidates.push_back(static_cast<int>(*number - 1));
      } else {
        const auto matched = match_production_text(part, g);
        if (!matched.syntax_ok) {
          extras.push_back(format_error(line_no, raw, matched.error, kExample));
          part_ok = false;
          break;
        }
        if (matched.matches.size() != 1) {
          const std::string reason =
              matched.matches.empty()
                  ? "找不到与该右部匹配的产生式（忽略 @动作 后须与文法一致）。"
                  : "右部匹配到多条产生式，请改用 #编号。";
          extras.push_back(make_item(label, CheckStatus::Mismatch, "", trim_copy(raw), reason,
                                     key_name));
          part_ok = false;
          break;
        }
        candidates.push_back(static_cast<int>(matched.matches.front()));
      }
    }
    if (!part_ok) {
      continue;
    }
    const auto cell_key = std::make_pair(*nt_id, static_cast<std::uint16_t>(term.token));
    if (answers.contains(cell_key)) {
      extras.push_back(make_item(label, CheckStatus::Extra, "", trim_copy(raw),
                                 "重复作答：同一格写了多行，以第一次为准。", key_name));
      continue;
    }
    Ll1Answer entry;
    entry.raw = trim_copy(raw);
    entry.label = label;
    entry.evidence_key = key_name;
    std::set<int> seen;
    for (int value : candidates) {
      if (!seen.insert(value).second) {
        entry.duplicates.push_back("#" + std::to_string(value + 1));
      }
    }
    entry.candidates.assign(seen.begin(), seen.end());
    answers.emplace(cell_key, std::move(entry));
  }

  // 规范非空格子集合：用于识别“填写空格子”。
  std::set<std::pair<std::uint16_t, std::uint16_t>> canonical_nonempty;
  for (std::size_t row = 0; row < names.size(); ++row) {
    const auto id = static_cast<std::uint16_t>(row + 1);
    for (TokenKind lookahead : terminals) {
      bool conflict_cell = false;
      const auto values = cell_candidates(table, id, lookahead, conflict_cell);
      if (!values.empty()) {
        canonical_nonempty.insert({id, static_cast<std::uint16_t>(lookahead)});
      }
    }
  }

  // 学生作答了规范表中不存在的格子 → 空格子 Extra（未被 %rows 过滤掉的行）。
  for (const auto& [cell_key, entry] : answers) {
    if (canonical_nonempty.contains(cell_key)) continue;
    if (rows_active && !rows_filter.contains(cell_key.first)) continue;
    empty_cell_extras.push_back(make_item(
        entry.label, CheckStatus::Extra, "", entry.raw,
        "该格在 LL(1) 表中为空（空格子），不应填写产生式；请检查非终结符与前瞻符是否配对。",
        entry.evidence_key));
  }

  for (std::size_t row = 0; row < names.size(); ++row) {
    const auto id = static_cast<std::uint16_t>(row + 1);
    if (rows_active && !rows_filter.contains(id)) continue;
    for (TokenKind lookahead : terminals) {
      bool conflict_cell = false;
      const auto expected_values = cell_candidates(table, id, lookahead, conflict_cell);
      if (expected_values.empty()) continue;
      const auto label = label_for(names[row], token_kind_name(lookahead));
      const auto key_name =
          "ll1:" + names[row] + "," + std::string(token_kind_name(lookahead));
      const std::string expected_text = candidate_numbers(expected_values);
      const auto found = answers.find({id, static_cast<std::uint16_t>(lookahead)});
      if (found == answers.end()) {
        std::string explanation = "未作答：该格应填 " + expected_text + "。";
        if (conflict_cell) explanation += kDanglingElseHint;
        else explanation += "LL(1) 表格 M[A, a] 填写 SELECT 集含 a 的 A 的产生式。";
        report.items.push_back(make_item(label, CheckStatus::Missing, expected_text, "",
                                         std::move(explanation), key_name));
        continue;
      }
      const Ll1Answer& given = found->second;
      std::vector<std::string> missing;
      std::vector<std::string> extra;
      for (int value : expected_values) {
        if (std::find(given.candidates.begin(), given.candidates.end(), value) ==
            given.candidates.end()) {
          missing.push_back("#" + std::to_string(value + 1));
        }
      }
      for (int value : given.candidates) {
        if (std::find(expected_values.begin(), expected_values.end(), value) ==
            expected_values.end()) {
          extra.push_back("#" + std::to_string(value + 1));
        }
      }
      const bool equal = missing.empty() && extra.empty();
      std::string explanation;
      if (equal) {
        explanation = "集合一致。";
        if (conflict_cell) explanation += kDanglingElseHint;
        else explanation += "LL(1) 表格 M[A, a] 填写 SELECT 集含 a 的 A 的产生式。";
      } else {
        if (!missing.empty()) explanation += "缺少 " + join_text(missing, "、");
        if (!extra.empty()) {
          if (!explanation.empty()) explanation += "；";
          explanation += "多写了 " + join_text(extra, "、");
        }
        explanation += "。";
        if (conflict_cell) explanation += kDanglingElseHint;
        else explanation += "LL(1) 表格 M[A, a] 填写 SELECT 集含 a 的 A 的产生式。";
      }
      append_duplicate_hint(explanation, given.duplicates);
      report.items.push_back(make_item(label, equal ? CheckStatus::Ok : CheckStatus::Mismatch,
                                       expected_text, given.raw, std::move(explanation), key_name));
    }
  }

  for (auto& item : empty_cell_extras) report.items.push_back(std::move(item));
  for (auto& extra : extras) report.items.push_back(std::move(extra));

  const std::size_t expected_conflicts = table.conflicts().size();
  const std::string expected_conflicts_text = std::to_string(expected_conflicts);
  if (!conflicts_answer.has_value()) {
    report.items.push_back(make_item(
        "冲突数", CheckStatus::Missing, expected_conflicts_text, "",
        "未作答：请用 %conflicts " + expected_conflicts_text +
            " 写出 LL(1) 预测分析表的冲突数。",
        "ll1:conflicts"));
  } else {
    const bool ok = conflicts_answer->value == expected_conflicts;
    std::string explanation;
    if (ok) {
      explanation = "冲突数正确：本文法仅存在悬空 else 一处移进-归约冲突（M[ElseOpt, else]）。";
    } else {
      explanation = "冲突数应为 " + expected_conflicts_text +
                    "；本文法仅存在悬空 else 一处移进-归约冲突（M[ElseOpt, else]）。";
    }
    report.items.push_back(make_item("冲突数", ok ? CheckStatus::Ok : CheckStatus::Mismatch,
                                     expected_conflicts_text, conflicts_answer->raw,
                                     std::move(explanation), "ll1:conflicts"));
  }
  return report;
}

}  // namespace

HandcheckReport check_first_follow(std::string_view answer, const grammar::Grammar& grammar) {
  return run_first_follow_check(answer, grammar);
}

HandcheckReport check_select(std::string_view answer, const grammar::Grammar& grammar) {
  return run_select_check(answer, grammar);
}

HandcheckReport check_ll1_table(std::string_view answer, const grammar::Grammar& grammar) {
  return run_ll1_table_check(answer, grammar);
}

// ---------------------------------------------------------------------------
// 规范答案渲染
// ---------------------------------------------------------------------------

std::string render_first_follow(const grammar::Grammar& grammar) {
  std::string out;
  const auto& names = grammar.nonterminals();
  for (std::size_t i = 0; i < names.size(); ++i) {
    const auto id = static_cast<std::uint16_t>(i + 1);
    out += "FIRST(" + names[i] + ") = " + render_set(grammar.first(id).list(), grammar.nullable(id)) +
           "\n";
  }
  for (std::size_t i = 0; i < names.size(); ++i) {
    const auto id = static_cast<std::uint16_t>(i + 1);
    out += "FOLLOW(" + names[i] + ") = " + render_set(grammar.follow(id).list(), false) + "\n";
  }
  return out;
}

std::string render_select(const grammar::Grammar& grammar) {
  std::string out;
  for (const grammar::Production& production : grammar.productions()) {
    out += "SELECT(#" + std::to_string(production.index + 1) + ") = " +
           render_set(grammar.select(production).list(), false) + "\n";
  }
  return out;
}

std::string render_ll1_table(const grammar::Grammar& grammar) {
  grammar::LL1Table table;
  grammar::LL1Table::build(grammar, table);
  std::string out;
  const auto& names = grammar.nonterminals();
  for (std::size_t row = 0; row < names.size(); ++row) {
    const auto id = static_cast<std::uint16_t>(row + 1);
    for (TokenKind lookahead : table.terminals()) {
      bool conflict_cell = false;
      const auto values = cell_candidates(table, id, lookahead, conflict_cell);
      if (values.empty()) continue;
      out += "M[" + names[row] + ", " + std::string(token_kind_name(lookahead)) + "] = " +
             candidate_numbers(values) + "\n";
    }
  }
  out += "%conflicts " + std::to_string(table.conflicts().size()) + "\n";
  return out;
}

// ---------------------------------------------------------------------------
// 课程文法加载与插件注册
// ---------------------------------------------------------------------------

bool load_course_grammar(grammar::Grammar& out, std::string& error) {
  // A2 合入后把此函数体改为 Grammar::load_text(embedded_pl0_grammar(), ...) 即可，其余代码不变。
  // 查找顺序：环境变量 PL0_GRAMMAR，否则从当前目录逐级向上最多 8 层找 grammar/pl0.grammar。
  std::string path;
  if (const auto env = environment_value("PL0_GRAMMAR"); env && !env->empty()) {
    path = *env;
  } else {
    std::error_code ec;
    auto directory = std::filesystem::current_path(ec);
    for (int depth = 0; depth < 8 && !ec; ++depth) {
      const auto candidate = directory / "grammar" / "pl0.grammar";
      if (std::filesystem::exists(candidate, ec)) {
        path = candidate.string();
        break;
      }
      if (!directory.has_parent_path()) break;
      directory = directory.parent_path();
    }
  }
  if (path.empty()) {
    error = "找不到文法文件 grammar/pl0.grammar：请在仓库内运行或设置 PL0_GRAMMAR。";
    return false;
  }
  static std::mutex mutex;
  static std::map<std::string, grammar::Grammar> cache;
  {
    std::lock_guard<std::mutex> lock(mutex);
    if (const auto found = cache.find(path); found != cache.end()) {
      out = found->second;
      return true;
    }
  }
  grammar::Grammar loaded;
  std::string load_error;
  if (!grammar::Grammar::load(path, loaded, load_error)) {
    error = load_error + "（请在仓库内运行或设置 PL0_GRAMMAR）";
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(mutex);
    cache.emplace(path, loaded);
  }
  out = std::move(loaded);
  return true;
}

void register_grammar_checkers(CheckerRegistry& registry) {
  registry.register_checker(
      {"first_follow", [](std::string_view answer, const pipeline::CompileResult&) {
         grammar::Grammar grammar;
         std::string error;
         if (!load_course_grammar(grammar, error)) throw std::runtime_error(error);
         return check_first_follow(answer, grammar);
       }});
  registry.register_checker(
      {"select", [](std::string_view answer, const pipeline::CompileResult&) {
         grammar::Grammar grammar;
         std::string error;
         if (!load_course_grammar(grammar, error)) throw std::runtime_error(error);
         return check_select(answer, grammar);
       }});
  registry.register_checker(
      {"ll1_table", [](std::string_view answer, const pipeline::CompileResult&) {
         grammar::Grammar grammar;
         std::string error;
         if (!load_course_grammar(grammar, error)) throw std::runtime_error(error);
         return check_ll1_table(answer, grammar);
       }});
}

}  // namespace pl0::quiz
