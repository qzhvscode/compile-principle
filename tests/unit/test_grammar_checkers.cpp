// tests/unit/test_grammar_checkers.cpp —— 文法核对插件（first_follow / select / ll1_table）。
//
// 单测用 __FILE__ 推导仓库根目录加载 grammar/pl0.grammar，不依赖当前工作目录。
// 所有期望值都先用独立手写真值核对，再从 render_* 规范答案出发做写法等价变换与变异定位。

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/grammar/grammar.hpp"
#include "../../src/grammar/ll1.hpp"
#include "../../src/pipeline/explain.hpp"
#include "../../src/quiz/checkers/grammar_checkers.hpp"
#include "../../src/quiz/handcheck.hpp"
#include "check.hpp"

namespace p5_test {
pl0::pipeline::CompileResult compile_fixture(std::string_view name, pl0::Profile profile);
}

namespace {

using namespace pl0;
using namespace pl0::quiz;

std::filesystem::path repo_root() {
  return std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
}

grammar::Grammar load_grammar() {
  grammar::Grammar grammar;
  std::string error;
  const auto path = (repo_root() / "grammar" / "pl0.grammar").string();
  if (!grammar::Grammar::load(path, grammar, error)) throw std::runtime_error(error);
  return grammar;
}

std::string read_text(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream out;
  out << in.rdbuf();
  return out.str();
}

using grammar::Grammar;
using grammar::LL1Table;
using grammar::Production;
using grammar::TerminalSet;

std::uint16_t nt_id(const Grammar& g, std::string_view name) {
  for (std::size_t i = 0; i < g.nonterminals().size(); ++i) {
    if (g.nonterminals()[i] == name) return static_cast<std::uint16_t>(i + 1);
  }
  CHECK(false);
  return 0;
}

bool has_token(const TerminalSet& set, std::string_view name) {
  const auto kind = token_kind_from_name(name);
  if (!kind) return false;
  return set.contains(*kind);
}

HandcheckReport finish_report(HandcheckReport report) {
  report.total = report.items.size();
  report.ok_count = 0;
  for (const HandcheckItem& item : report.items) {
    if (item.status == CheckStatus::Ok) ++report.ok_count;
    else if (!report.first_error) report.first_error = item.item;
  }
  report.passed = report.ok_count == report.total;
  return report;
}

HandcheckReport run_first_follow(std::string_view answer, const Grammar& grammar) {
  return finish_report(check_first_follow(answer, grammar));
}

HandcheckReport run_select(std::string_view answer, const Grammar& grammar) {
  return finish_report(check_select(answer, grammar));
}

HandcheckReport run_ll1(std::string_view answer, const Grammar& grammar) {
  return finish_report(check_ll1_table(answer, grammar));
}
const HandcheckItem* find_item(const HandcheckReport& report, std::string_view id) {
  const auto it = std::ranges::find(report.items, id, &HandcheckItem::item);
  return it == report.items.end() ? nullptr : &*it;
}

std::size_t non_ok_count(const HandcheckReport& report) { return report.total - report.ok_count; }

const HandcheckItem* find_non_ok_item(const HandcheckReport& report) {
  const HandcheckItem* found = nullptr;
  for (const HandcheckItem& item : report.items) {
    if (item.status == CheckStatus::Ok) continue;
    if (found != nullptr) return nullptr;
    found = &item;
  }
  return found;
}

void expect_single_error(const HandcheckReport& report, std::string_view id, CheckStatus status) {
  CHECK(!report.passed);
  CHECK_EQ(non_ok_count(report), std::size_t{1});
  const HandcheckItem* item = find_non_ok_item(report);
  CHECK(item != nullptr);
  if (item == nullptr) return;
  CHECK_EQ(item->item, std::string(id));
  CHECK(item->status == status);
  const std::string first_error = report.first_error.value_or("");
  CHECK_EQ(first_error, std::string(id));
}

std::vector<std::string> line_list(std::string_view text) {
  std::vector<std::string> lines;
  std::istringstream in{std::string(text)};
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    lines.push_back(line);
  }
  return lines;
}

std::size_t line_count(std::string_view text) { return line_list(text).size(); }

std::string line_containing(std::string_view text, std::string_view needle) {
  for (const std::string& line : line_list(text)) {
    if (line.find(needle) != std::string::npos) return line;
  }
  CHECK(false);
  return {};
}

std::string replace_once(std::string text, std::string_view from, std::string_view to) {
  const auto pos = text.find(from);
  CHECK(pos != std::string::npos);
  if (pos != std::string::npos) text.replace(pos, from.size(), to);
  return text;
}

std::string replace_all(std::string text, std::string_view from, std::string_view to) {
  if (from.empty()) return text;
  std::size_t pos = 0;
  while ((pos = text.find(from, pos)) != std::string::npos) {
    text.replace(pos, from.size(), to);
    pos += to.size();
  }
  return text;
}

std::string replace_line_containing(std::string_view text, std::string_view needle,
                                    std::string_view replacement) {
  std::istringstream in{std::string(text)};
  std::ostringstream out;
  bool done = false;
  for (std::string line; std::getline(in, line);) {
    if (!done && line.find(needle) != std::string::npos) {
      out << replacement << '\n';
      done = true;
    } else {
      out << line << '\n';
    }
  }
  CHECK(done);
  return out.str();
}

std::string remove_line_containing(std::string_view text, std::string_view needle) {
  std::istringstream in{std::string(text)};
  std::ostringstream out;
  bool removed = false;
  for (std::string line; std::getline(in, line);) {
    if (!removed && line.find(needle) != std::string::npos) {
      removed = true;
      continue;
    }
    out << line << '\n';
  }
  CHECK(removed);
  return out.str();
}

std::string append_line(std::string_view text, std::string_view line) {
  std::string out(text);
  if (!out.empty() && out.back() != '\n') out += '\n';
  out += line;
  out += '\n';
  return out;
}

std::string to_crlf(std::string_view text) {
  std::string out;
  for (char c : text) {
    if (c == '\n') out += '\r';
    out += c;
  }
  return out;
}

std::string trim_copy(std::string_view text) {
  const auto first = text.find_first_not_of(" \t\r\n");
  if (first == std::string_view::npos) return {};
  const auto last = text.find_last_not_of(" \t\r\n");
  return std::string(text.substr(first, last - first + 1));
}

std::vector<std::string> split_set_tokens(std::string_view inner) {
  std::vector<std::string> tokens;
  std::string current;
  bool quoted = false;
  for (char c : inner) {
    if (c == '\'') {
      quoted = !quoted;
      current += c;
    } else if (c == ',' && !quoted) {
      tokens.push_back(trim_copy(current));
      current.clear();
    } else {
      current += c;
    }
  }
  tokens.push_back(trim_copy(current));
  std::vector<std::string> out;
  for (const std::string& token : tokens) {
    if (!token.empty()) out.push_back(token);
  }
  return out;
}

// 把每行花括号集合里的终结符都加上单引号（已经加过的、ε 保持不变）。
std::string quote_all_terminals(std::string_view text) {
  std::ostringstream out;
  for (const std::string& line : line_list(text)) {
    const auto open = line.find('{');
    const auto close = line.rfind('}');
    if (open == std::string::npos || close == std::string::npos || close < open) {
      out << line << '\n';
      continue;
    }
    const auto tokens = split_set_tokens(std::string_view(line).substr(open + 1, close - open - 1));
    std::string rebuilt;
    for (const std::string& token : tokens) {
      if (!rebuilt.empty()) rebuilt += ", ";
      if (token == "ε" || token.front() == '\'') rebuilt += token;
      else rebuilt += "'" + token + "'";
    }
    out << line.substr(0, open + 1) << rebuilt << line.substr(close) << '\n';
  }
  return out.str();
}

std::string reverse_set_order(std::string_view text) {
  std::ostringstream out;
  for (const std::string& line : line_list(text)) {
    const auto open = line.find('{');
    const auto close = line.rfind('}');
    if (open == std::string::npos || close == std::string::npos || close < open) {
      out << line << '\n';
      continue;
    }
    auto tokens = split_set_tokens(std::string_view(line).substr(open + 1, close - open - 1));
    std::reverse(tokens.begin(), tokens.end());
    std::string rebuilt;
    for (const std::string& token : tokens) {
      if (!rebuilt.empty()) rebuilt += ", ";
      rebuilt += token;
    }
    out << line.substr(0, open + 1) << rebuilt << line.substr(close) << '\n';
  }
  return out.str();
}

// FIRST(X) = {a, b} → FIRST X: a b（ε 写成 eps，花括号与逗号都省去）。
std::string first_follow_shorthand(std::string_view text) {
  std::ostringstream out;
  for (const std::string& line : line_list(text)) {
    const auto open = line.find('{');
    const auto close = line.rfind('}');
    const auto left_paren = line.find('(');
    const auto right_paren = line.find(')');
    if (open == std::string::npos || close == std::string::npos || left_paren == std::string::npos ||
        right_paren == std::string::npos) {
      out << line << '\n';
      continue;
    }
    const auto kind = line.substr(0, left_paren);
    const auto name = line.substr(left_paren + 1, right_paren - left_paren - 1);
    const auto tokens = split_set_tokens(std::string_view(line).substr(open + 1, close - open - 1));
    std::string joined;
    for (const std::string& token : tokens) {
      if (!joined.empty()) joined += " ";
      joined += token == "ε" ? "eps" : token;
    }
    out << kind << ' ' << name << ": " << joined << '\n';
  }
  return out.str();
}

std::string production_text_raw(const Production& production, bool with_actions) {
  std::string out = production.lhsName + " ->";
  bool any = false;
  for (const grammar::Symbol& symbol : production.rhs) {
    if (symbol.kind == grammar::Symbol::Kind::Action) {
      if (!with_actions) continue;
      out += " @" + symbol.text;
      any = true;
    } else if (symbol.kind == grammar::Symbol::Kind::Terminal) {
      out += " '" + symbol.text + "'";
      any = true;
    } else {
      out += " " + symbol.text;
      any = true;
    }
  }
  if (!any) out += " ε";
  return out;
}

std::string select_to_production_text(std::string_view text, const Grammar& g, bool with_actions) {
  std::ostringstream out;
  for (const std::string& line : line_list(text)) {
    if (!line.starts_with("SELECT(#")) {
      out << line << '\n';
      continue;
    }
    const auto close = line.find(')');
    std::size_t number = 0;
    for (std::size_t i = 8; i < close; ++i) {
      number = number * 10 + static_cast<std::size_t>(line[i] - '0');
    }
    const auto eq = line.find(" = ");
    const auto rest = line.substr(eq + 3);
    const Production& production = g.productions().at(number - 1);
    out << "SELECT(" << production_text_raw(production, with_actions) << ") = " << rest << '\n';
  }
  return out.str();
}

std::size_t nonempty_cell_count(const Grammar& g, std::size_t* conflict_count = nullptr) {
  LL1Table table;
  LL1Table::build(g, table);
  std::size_t count = 0;
  for (const auto& row : table.table()) {
    for (int cell : row) {
      if (cell >= 0) ++count;
    }
  }
  if (conflict_count != nullptr) *conflict_count = table.conflicts().size();
  return count;
}

struct CwdGuard {
  std::filesystem::path previous;
  CwdGuard() : previous(std::filesystem::current_path()) {}
  ~CwdGuard() {
    std::error_code ec;
    std::filesystem::current_path(previous, ec);
  }
};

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

void set_env(const char* name, const std::string& value) {
#ifdef _WIN32
  _putenv_s(name, value.c_str());
#else
  setenv(name, value.c_str(), 1);
#endif
}

void unset_env(const char* name) {
#ifdef _WIN32
  _putenv_s(name, "");
#else
  unsetenv(name);
#endif
}

struct EnvGuard {
  std::optional<std::string> previous;
  explicit EnvGuard(const char* name) { previous = environment_value(name); }
  ~EnvGuard() {
    if (previous) {
      set_env("PL0_GRAMMAR", *previous);
    } else {
      unset_env("PL0_GRAMMAR");
    }
  }
};

}  // namespace

TEST_CASE("文法核对：独立手写真值与规范渲染") {
  const Grammar grammar = load_grammar();
  CHECK_EQ(grammar.nonterminals().size(), std::size_t{35});
  CHECK_EQ(grammar.productions().size(), std::size_t{69});

  // FIRST(Exp) = {+, -, IDENT, INTEGER, (}（不含 ε）
  const TerminalSet& first_exp = grammar.first(nt_id(grammar, "Exp"));
  for (const std::string_view token : {"+", "-", "IDENT", "INTEGER", "("}) {
    CHECK(has_token(first_exp, token));
  }
  CHECK_EQ(first_exp.list().size(), std::size_t{5});
  CHECK(!grammar.nullable(nt_id(grammar, "Exp")));

  // FIRST(Statement) = {IDENT, if, while, call, begin, read, write}（不含 ε）
  const TerminalSet& first_statement = grammar.first(nt_id(grammar, "Statement"));
  for (const std::string_view token : {"IDENT", "if", "while", "call", "begin", "read", "write"}) {
    CHECK(has_token(first_statement, token));
  }
  CHECK_EQ(first_statement.list().size(), std::size_t{7});
  CHECK(!grammar.nullable(nt_id(grammar, "Statement")));

  // FIRST(Block) 含 const, var, procedure, begin
  const TerminalSet& first_block = grammar.first(nt_id(grammar, "Block"));
  for (const std::string_view token : {"const", "var", "procedure", "begin"}) {
    CHECK(has_token(first_block, token));
  }
  CHECK_EQ(first_block.list().size(), std::size_t{4});

  // FOLLOW(ElseOpt) = FOLLOW(Statement) = {;, end, else}
  const TerminalSet& follow_statement = grammar.follow(nt_id(grammar, "Statement"));
  const TerminalSet& follow_else_opt = grammar.follow(nt_id(grammar, "ElseOpt"));
  CHECK_EQ(follow_statement.list().size(), std::size_t{3});
  CHECK_EQ(follow_else_opt.list().size(), std::size_t{3});
  CHECK(follow_statement.list() == follow_else_opt.list());
  for (const std::string_view token : {";", "end", "else"}) {
    CHECK(has_token(follow_statement, token));
    CHECK(has_token(follow_else_opt, token));
  }

  // FOLLOW(Prog) = {EOF}
  const TerminalSet& follow_prog = grammar.follow(nt_id(grammar, "Prog"));
  CHECK_EQ(follow_prog.list().size(), std::size_t{1});
  CHECK(has_token(follow_prog, "EOF"));

  // 规范渲染：种别码升序、ε 放最后。
  const std::string ff = render_first_follow(grammar);
  CHECK_EQ(line_count(ff), std::size_t{70});
  CHECK(ff.find("FIRST(Exp) = {IDENT, INTEGER, +, -, (}\n") != std::string::npos);
  CHECK(ff.find("FIRST(Statement) = {IDENT, begin, if, while, call, read, write}\n") !=
        std::string::npos);
  CHECK(ff.find("FIRST(Block) = {const, var, procedure, begin}\n") != std::string::npos);
  CHECK(ff.find("FIRST(ElseOpt) = {else, ε}\n") != std::string::npos);
  CHECK(ff.find("FOLLOW(Statement) = {end, else, ;}\n") != std::string::npos);
  CHECK(ff.find("FOLLOW(ElseOpt) = {end, else, ;}\n") != std::string::npos);
  CHECK(ff.find("FOLLOW(Prog) = {EOF}\n") != std::string::npos);

  // SELECT 编号从 1 起：69 条。
  const std::string sel = render_select(grammar);
  CHECK_EQ(line_count(sel), std::size_t{69});
  CHECK(sel.starts_with("SELECT(#1) = {program}\n"));
  CHECK(sel.find("SELECT(#2) = {const, var, procedure, begin}\n") != std::string::npos);
  CHECK(sel.find("SELECT(#69) = {(}\n") != std::string::npos);

  // LL(1) 表：M[ElseOpt, else] 为双候选冲突格，冲突数 1。
  LL1Table table;
  CHECK(LL1Table::build(grammar, table));
  CHECK_EQ(table.conflicts().size(), std::size_t{1});
  CHECK(table.entry(nt_id(grammar, "ElseOpt"), TokenKind::KwElse) >= 0);
  const std::string table_text = render_ll1_table(grammar);
  const std::string conflict_line = line_containing(table_text, "M[ElseOpt, else] = ");
  CHECK_EQ(std::count(conflict_line.begin(), conflict_line.end(), '#'), std::ptrdiff_t{2});
  CHECK(conflict_line.find(" | ") != std::string::npos);
  CHECK(table_text.find("M[Prog, program] = #1\n") != std::string::npos);
  CHECK(table_text.ends_with("%conflicts 1\n"));
  CHECK_EQ(line_count(table_text), nonempty_cell_count(grammar) + 1);
}

TEST_CASE("文法核对：first_follow 正向全量、写法等价变换与过滤指令") {
  const Grammar grammar = load_grammar();
  const std::string base = render_first_follow(grammar);

  const HandcheckReport direct = run_first_follow(base, grammar);
  CHECK(direct.passed);
  CHECK_EQ(direct.total, std::size_t{70});
  CHECK_EQ(direct.ok_count, std::size_t{70});
  CHECK(!direct.first_error.has_value());
  for (const HandcheckItem& item : direct.items) {
    CHECK(item.status == CheckStatus::Ok);
    CHECK(item.evidence.size() == 1);
    CHECK_EQ(item.evidence[0].view, std::string("grammar"));
    CHECK(item.evidence[0].keys.size() == 1);
  }

  // 引号增删、$/# 互换、ε/eps/epsilon 替换、打乱顺序、CRLF、简写形式均全部 Ok。
  const std::string quoted = quote_all_terminals(base);
  const HandcheckReport quoted_report = run_first_follow(quoted, grammar);
  CHECK(quoted_report.passed);
  CHECK_EQ(quoted_report.total, std::size_t{70});

  for (const std::string_view eof_alias : {"$", "#"}) {
    const std::string swapped = replace_all(base, "EOF", eof_alias);
    const HandcheckReport swapped_report = run_first_follow(swapped, grammar);
    CHECK(swapped_report.passed);
    CHECK_EQ(swapped_report.total, std::size_t{70});
  }
  for (const std::string_view eps_alias : {"eps", "epsilon"}) {
    const std::string replaced = replace_all(base, "ε", eps_alias);
    const HandcheckReport replaced_report = run_first_follow(replaced, grammar);
    CHECK(replaced_report.passed);
    CHECK_EQ(replaced_report.total, std::size_t{70});
  }
  const HandcheckReport reversed_report = run_first_follow(reverse_set_order(base), grammar);
  CHECK(reversed_report.passed);
  CHECK_EQ(reversed_report.total, std::size_t{70});

  const HandcheckReport crlf_report = run_first_follow(to_crlf(base), grammar);
  CHECK(crlf_report.passed);
  CHECK_EQ(crlf_report.total, std::size_t{70});

  const std::string shorthand = first_follow_shorthand(base);
  CHECK(shorthand.starts_with("FIRST Prog: program\n"));
  const HandcheckReport shorthand_report = run_first_follow(shorthand, grammar);
  CHECK(shorthand_report.passed);
  CHECK_EQ(shorthand_report.total, std::size_t{70});

  // 空行与 # / // 注释行被忽略。
  const std::string commented = "# 注释行\n// 另一种注释\n\n" + base + "\n";
  const HandcheckReport commented_report = run_first_follow(commented, grammar);
  CHECK(commented_report.passed);
  CHECK_EQ(commented_report.total, std::size_t{70});

  // 重复元素去重，不判错，但在 explanation 中提示“重复写了 x”。
  const std::string duplicate = replace_once(
      base, "FIRST(Block) = {const, var, procedure, begin}",
      "FIRST(Block) = {const, const, var, procedure, begin}");
  const HandcheckReport duplicate_report = run_first_follow(duplicate, grammar);
  CHECK(duplicate_report.passed);
  const HandcheckItem* duplicate_item = find_item(duplicate_report, "FIRST(Block)");
  CHECK(duplicate_item != nullptr && duplicate_item->status == CheckStatus::Ok);
  if (duplicate_item != nullptr) {
    CHECK(duplicate_item->explanation.find("重复写了 const") != std::string::npos);
  }

  // %only FIRST / %only FOLLOW / %only Block, Exp。
  const auto lines = line_list(base);
  std::string only_first = "%only FIRST\n";
  for (std::size_t i = 0; i < 35; ++i) only_first += lines.at(i) + "\n";
  const HandcheckReport only_first_report = run_first_follow(only_first, grammar);
  CHECK(only_first_report.passed);
  CHECK_EQ(only_first_report.total, std::size_t{35});

  std::string only_follow = "%only FOLLOW\n";
  for (std::size_t i = 35; i < 70; ++i) only_follow += lines.at(i) + "\n";
  const HandcheckReport only_follow_report = run_first_follow(only_follow, grammar);
  CHECK(only_follow_report.passed);
  CHECK_EQ(only_follow_report.total, std::size_t{35});

  const std::string partial =
      "%only Block, Exp\n"
      "FIRST(Exp) = {+, -, IDENT, INTEGER, (}\n"
      "FOLLOW(Block) = {EOF, begin, ;}\n"
      "FIRST(Block) = {const, var, procedure, begin}\n"
      "FOLLOW(Exp) = {end, then, else, do, =, <>, <, <=, >, >=, ), ',', ;}\n";
  const HandcheckReport partial_report = run_first_follow(partial, grammar);
  CHECK(partial_report.passed);
  CHECK_EQ(partial_report.total, std::size_t{4});

  const HandcheckReport partial_missing =
      run_first_follow("%only Block\nFIRST(Block) = {const, var, procedure, begin}\n", grammar);
  CHECK(!partial_missing.passed);
  CHECK_EQ(partial_missing.total, std::size_t{2});
  CHECK_EQ(partial_missing.ok_count, std::size_t{1});
  expect_single_error(partial_missing, "FOLLOW(Block)", CheckStatus::Missing);

  const HandcheckReport kind_and_name =
      run_first_follow("%only FIRST Block\nFIRST(Block) = {const, var, procedure, begin}\n", grammar);
  CHECK(kind_and_name.passed);
  CHECK_EQ(kind_and_name.total, std::size_t{1});

  // 少答一行：Missing 且 given 为空。
  const std::string without_block = remove_line_containing(base, "FIRST(Block) = ");
  const HandcheckReport missing_report = run_first_follow(without_block, grammar);
  CHECK(!missing_report.passed);
  CHECK_EQ(missing_report.total, std::size_t{70});
  CHECK_EQ(missing_report.ok_count, std::size_t{69});
  expect_single_error(missing_report, "FIRST(Block)", CheckStatus::Missing);
  const HandcheckItem* missing_item = find_item(missing_report, "FIRST(Block)");
  CHECK(missing_item != nullptr && missing_item->given.empty());
  if (missing_item != nullptr) {
    CHECK_EQ(missing_item->expected, std::string("{const, var, procedure, begin}"));
    CHECK(missing_item->explanation.find("未作答") != std::string::npos);
  }
}

TEST_CASE("文法核对：first_follow 变异定位") {
  const Grammar grammar = load_grammar();
  const std::string base = render_first_follow(grammar);
  CHECK(run_first_follow(base, grammar).passed);

  // 1. 可空非终结符漏 ε。
  {
    const std::string mutated = replace_once(base, "FIRST(ConstOpt) = {const, ε}",
                                             "FIRST(ConstOpt) = {const}");
    const HandcheckReport report = run_first_follow(mutated, grammar);
    expect_single_error(report, "FIRST(ConstOpt)", CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, "FIRST(ConstOpt)");
    if (item != nullptr) {
      CHECK_EQ(item->expected, std::string("{const, ε}"));
      CHECK(item->explanation.find("缺少 ε") != std::string::npos);
      CHECK(item->explanation.find("可空") != std::string::npos);
    }
  }

  // 2. FOLLOW(Prog) 漏 $。
  {
    const std::string mutated = replace_line_containing(base, "FOLLOW(Prog) = ", "FOLLOW(Prog) = {}");
    const HandcheckReport report = run_first_follow(mutated, grammar);
    expect_single_error(report, "FOLLOW(Prog)", CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, "FOLLOW(Prog)");
    if (item != nullptr) {
      CHECK_EQ(item->expected, std::string("{EOF}"));
      CHECK(item->explanation.find("缺少 EOF") != std::string::npos);
      CHECK(item->explanation.find("$") != std::string::npos);
    }
  }

  // 3. FOLLOW(Statement) 漏传递终结符 else。
  {
    const std::string mutated = replace_line_containing(base, "FOLLOW(Statement) = ",
                                                        "FOLLOW(Statement) = {end, ;}");
    const HandcheckReport report = run_first_follow(mutated, grammar);
    expect_single_error(report, "FOLLOW(Statement)", CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, "FOLLOW(Statement)");
    if (item != nullptr) {
      CHECK_EQ(item->expected, std::string("{end, else, ;}"));
      CHECK(item->explanation.find("缺少 else") != std::string::npos);
      CHECK(item->explanation.find("FOLLOW") != std::string::npos);
    }
  }

  // 4. FIRST 多写非法（不属于该集合的）终结符。
  {
    const std::string mutated = replace_line_containing(
        base, "FIRST(Block) = ", "FIRST(Block) = {const, var, procedure, begin, end}");
    const HandcheckReport report = run_first_follow(mutated, grammar);
    expect_single_error(report, "FIRST(Block)", CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, "FIRST(Block)");
    if (item != nullptr) {
      CHECK_EQ(item->expected, std::string("{const, var, procedure, begin}"));
      CHECK(item->explanation.find("多写了 end") != std::string::npos);
    }
  }

  // 5. 未知非终结符 FIRST(Foo) → Extra。
  {
    const std::string mutated = append_line(base, "FIRST(Foo) = {begin}");
    const HandcheckReport report = run_first_follow(mutated, grammar);
    expect_single_error(report, "FIRST(Foo)", CheckStatus::Extra);
    const HandcheckItem* item = find_item(report, "FIRST(Foo)");
    if (item != nullptr) {
      CHECK(item->expected.empty());
      CHECK(item->explanation.find("未知非终结符") != std::string::npos);
      CHECK(item->explanation.find("Foo") != std::string::npos);
    }
  }

  // 6. 格式错误行 → Mismatch，item 为“第 N 行”，explanation 以“格式错误：”开头并附示例。
  {
    const std::string mutated = append_line(base, "FIRST(Block = {begin}");
    const HandcheckReport report = run_first_follow(mutated, grammar);
    const std::string label = "第 " + std::to_string(line_count(base) + 1) + " 行";
    expect_single_error(report, label, CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, label);
    if (item != nullptr) {
      CHECK(item->expected.find("FIRST(Block)") != std::string::npos);
      CHECK(item->explanation.starts_with("格式错误："));
      CHECK(item->explanation.find("正确示例") != std::string::npos);
    }
  }

  // 7. FOLLOW 写了 ε → Mismatch，并说明“FOLLOW 集不含 ε”。
  {
    const std::string mutated = replace_line_containing(
        base, "FOLLOW(Statement) = ", "FOLLOW(Statement) = {end, else, ;, ε}");
    const HandcheckReport report = run_first_follow(mutated, grammar);
    expect_single_error(report, "FOLLOW(Statement)", CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, "FOLLOW(Statement)");
    if (item != nullptr) {
      CHECK(item->explanation.find("FOLLOW 集不含 ε") != std::string::npos);
      CHECK(item->explanation.find("多写了 ε") != std::string::npos);
    }
  }

  // 8. 集合里写未知终结符 → Extra。
  {
    const std::string mutated = replace_line_containing(
        base, "FIRST(Block) = ", "FIRST(Block) = {const, var, procedure, begin, foo}");
    const HandcheckReport report = run_first_follow(mutated, grammar);
    expect_single_error(report, "FIRST(Block)", CheckStatus::Extra);
    const HandcheckItem* item = find_item(report, "FIRST(Block)");
    if (item != nullptr) {
      CHECK(item->explanation.find("未知终结符") != std::string::npos);
      CHECK(item->explanation.find("foo") != std::string::npos);
    }
  }

  // 9. 重复作答同一项 → Extra，不覆盖第一次作答。
  {
    const std::string mutated = append_line(base, "FIRST(Prog) = {program}");
    const HandcheckReport report = run_first_follow(mutated, grammar);
    expect_single_error(report, "FIRST(Prog)", CheckStatus::Extra);
    const HandcheckItem* item = find_non_ok_item(report);
    if (item != nullptr) CHECK(item->explanation.find("重复作答") != std::string::npos);
  }
}

TEST_CASE("文法核对：select 正向全量、写法等价变换与过滤指令") {
  const Grammar grammar = load_grammar();
  const std::string base = render_select(grammar);

  const HandcheckReport direct = run_select(base, grammar);
  CHECK(direct.passed);
  CHECK_EQ(direct.total, std::size_t{69});
  CHECK_EQ(direct.ok_count, std::size_t{69});
  CHECK(!direct.first_error.has_value());
  for (const HandcheckItem& item : direct.items) {
    CHECK(item.status == CheckStatus::Ok);
    CHECK(item.evidence.size() == 1);
    CHECK_EQ(item.evidence[0].view, std::string("grammar"));
    CHECK(item.evidence[0].keys.size() == 1);
    CHECK(item.evidence[0].keys[0].starts_with("select:#"));
  }

  const HandcheckReport quoted_report = run_select(quote_all_terminals(base), grammar);
  CHECK(quoted_report.passed);
  CHECK_EQ(quoted_report.total, std::size_t{69});

  const HandcheckReport reversed_report = run_select(reverse_set_order(base), grammar);
  CHECK(reversed_report.passed);
  CHECK_EQ(reversed_report.total, std::size_t{69});

  const HandcheckReport crlf_report = run_select(to_crlf(base), grammar);
  CHECK(crlf_report.passed);
  CHECK_EQ(crlf_report.total, std::size_t{69});

  // 用产生式原文（含 @动作、空产生式写 ε）作答，全部唯一匹配。
  const std::string text_form = select_to_production_text(base, grammar, true);
  CHECK(text_form.find("SELECT(RelOp -> '=') = {=}\n") != std::string::npos);
  CHECK(text_form.find("SELECT(ConstOpt -> 'const' ConstItem ConstTail) = {const}\n") !=
        std::string::npos);
  CHECK(text_form.find("@program_begin") != std::string::npos);
  const HandcheckReport text_report = run_select(text_form, grammar);
  CHECK(text_report.passed);
  CHECK_EQ(text_report.total, std::size_t{69});

  // 省略 @动作 与 ε（空右部直接写 A ->）同样匹配。
  std::string no_actions = select_to_production_text(base, grammar, false);
  no_actions = replace_all(no_actions, " -> ε)", " -> )");
  CHECK(no_actions.find("@") == std::string::npos);
  const HandcheckReport no_actions_report = run_select(no_actions, grammar);
  CHECK(no_actions_report.passed);
  CHECK_EQ(no_actions_report.total, std::size_t{69});

  // 引号与空白宽松：',', VarItem 写成无引号逗号也可匹配。
  const std::string loose =
      "SELECT(VarTail -> , VarItem   VarTail) = {','}\n"
      "%only #11\n";
  const HandcheckReport loose_report = run_select(loose, grammar);
  CHECK(loose_report.passed);
  CHECK_EQ(loose_report.total, std::size_t{1});

  // %only #3, #12 只核对两条。
  const std::string partial = "%only #3, #12\n" + line_containing(base, "SELECT(#3) = ") + "\n" +
                              line_containing(base, "SELECT(#12) = ") + "\n";
  const HandcheckReport partial_report = run_select(partial, grammar);
  CHECK(partial_report.passed);
  CHECK_EQ(partial_report.total, std::size_t{2});

  // 部分作答漏一条 → Missing。
  const HandcheckReport partial_missing =
      run_select("%only #3, #12\n" + line_containing(base, "SELECT(#3) = ") + "\n", grammar);
  CHECK(!partial_missing.passed);
  CHECK_EQ(partial_missing.total, std::size_t{2});
  CHECK_EQ(partial_missing.ok_count, std::size_t{1});
  expect_single_error(partial_missing, "SELECT(#12)", CheckStatus::Missing);

  // %only 越界编号 → Extra。
  const HandcheckReport only_out_of_range = run_select("%only #70\n", grammar);
  CHECK(!only_out_of_range.passed);
  const HandcheckItem* only_item = find_item(only_out_of_range, "%only");
  CHECK(only_item != nullptr && only_item->status == CheckStatus::Extra);
  if (only_item != nullptr) CHECK(only_item->explanation.find("越界") != std::string::npos);

  // 重复元素去重并提示。
  const std::string duplicate = replace_line_containing(
      base, "SELECT(#1) = ", "SELECT(#1) = {program, program}");
  const HandcheckReport duplicate_report = run_select(duplicate, grammar);
  CHECK(duplicate_report.passed);
  const HandcheckItem* duplicate_item = find_item(duplicate_report, "SELECT(#1)");
  CHECK(duplicate_item != nullptr && duplicate_item->status == CheckStatus::Ok);
  if (duplicate_item != nullptr) {
    CHECK(duplicate_item->explanation.find("重复写了 program") != std::string::npos);
  }

  // 少答一行 → Missing 且 expected 为规范集合。
  const std::string without_first = remove_line_containing(base, "SELECT(#1) = ");
  const HandcheckReport missing_report = run_select(without_first, grammar);
  CHECK(!missing_report.passed);
  CHECK_EQ(missing_report.total, std::size_t{69});
  CHECK_EQ(missing_report.ok_count, std::size_t{68});
  expect_single_error(missing_report, "SELECT(#1)", CheckStatus::Missing);
  const HandcheckItem* missing_item = find_item(missing_report, "SELECT(#1)");
  CHECK(missing_item != nullptr && missing_item->given.empty());
  if (missing_item != nullptr) {
    CHECK_EQ(missing_item->expected, std::string("{program}"));
    CHECK(missing_item->explanation.find("未作答") != std::string::npos);
  }
}

TEST_CASE("文法核对：select 变异定位") {
  const Grammar grammar = load_grammar();
  const std::string base = render_select(grammar);
  CHECK(run_select(base, grammar).passed);

  // 找 ElseOpt -> ε 的产生式编号。
  std::size_t else_empty_number = 0;
  for (const Production& production : grammar.productions()) {
    if (production.lhsName == "ElseOpt" && production.rhs.empty()) {
      else_empty_number = production.index + 1;
    }
  }
  CHECK(else_empty_number != 0);
  const std::string else_empty_prefix =
      "SELECT(#" + std::to_string(else_empty_number) + ") = ";
  const std::string else_empty_line = line_containing(base, else_empty_prefix);
  CHECK_EQ(else_empty_line, std::string("SELECT(#34) = {end, else, ;}"));

  // 1. SELECT(ElseOpt -> ε) 漏并 else → Mismatch，提示“右部可空，应并入 FOLLOW(左部)”。
  {
    const std::string mutated = replace_line_containing(
        base, else_empty_prefix, "SELECT(#34) = {end, ;}");
    const HandcheckReport report = run_select(mutated, grammar);
    const std::string label = "SELECT(#" + std::to_string(else_empty_number) + ")";
    expect_single_error(report, label, CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, label);
    if (item != nullptr) {
      CHECK_EQ(item->expected, std::string("{end, else, ;}"));
      CHECK(item->explanation.find("缺少 else") != std::string::npos);
      CHECK(item->explanation.find("右部可空，应并入 FOLLOW(左部)") != std::string::npos);
    }
  }

  // 2. 多写终结符 → Mismatch。
  {
    const std::string mutated =
        replace_line_containing(base, "SELECT(#1) = ", "SELECT(#1) = {program, begin}");
    const HandcheckReport report = run_select(mutated, grammar);
    expect_single_error(report, "SELECT(#1)", CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, "SELECT(#1)");
    if (item != nullptr) {
      CHECK_EQ(item->expected, std::string("{program}"));
      CHECK(item->explanation.find("多写了 begin") != std::string::npos);
    }
  }

  // 3. 编号越界 → Extra。
  {
    const std::string mutated = append_line(base, "SELECT(#70) = {else}");
    const HandcheckReport report = run_select(mutated, grammar);
    expect_single_error(report, "SELECT(#70)", CheckStatus::Extra);
    const HandcheckItem* item = find_item(report, "SELECT(#70)");
    if (item != nullptr) {
      CHECK(item->expected.empty());
      CHECK(item->explanation.find("越界") != std::string::npos);
    }
  }

  // 4. 右部不存在 → Extra。
  {
    const std::string mutated = append_line(base, "SELECT(VarTail -> ')') = {else}");
    const HandcheckReport report = run_select(mutated, grammar);
    const std::string label = "SELECT(VarTail -> ')')";
    expect_single_error(report, label, CheckStatus::Extra);
    const HandcheckItem* item = find_item(report, label);
    if (item != nullptr) CHECK(item->explanation.find("找不到") != std::string::npos);
  }

  // 5. 格式错误行 → Mismatch（第 N 行 + 示例）。
  {
    const std::string mutated = append_line(base, "SELECT(#1 = {program}");
    const HandcheckReport report = run_select(mutated, grammar);
    const std::string label = "第 " + std::to_string(line_count(base) + 1) + " 行";
    expect_single_error(report, label, CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, label);
    if (item != nullptr) {
      CHECK(item->expected.find("SELECT(") != std::string::npos);
      CHECK(item->explanation.starts_with("格式错误："));
      CHECK(item->explanation.find("正确示例") != std::string::npos);
    }
  }

  // 6. SELECT 写了 ε → Mismatch，并说明“SELECT 集不含 ε”。
  {
    const std::string mutated = replace_line_containing(
        base, else_empty_prefix, "SELECT(#34) = {end, else, ;, ε}");
    const HandcheckReport report = run_select(mutated, grammar);
    const std::string label = "SELECT(#" + std::to_string(else_empty_number) + ")";
    expect_single_error(report, label, CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, label);
    if (item != nullptr) {
      CHECK(item->explanation.find("多写了 ε") != std::string::npos);
      CHECK(item->explanation.find("SELECT 集不含 ε") != std::string::npos);
    }
  }

  // 7. 集合里写未知终结符 → Extra。
  {
    const std::string mutated =
        replace_line_containing(base, "SELECT(#1) = ", "SELECT(#1) = {program, foo}");
    const HandcheckReport report = run_select(mutated, grammar);
    expect_single_error(report, "SELECT(#1)", CheckStatus::Extra);
    const HandcheckItem* item = find_item(report, "SELECT(#1)");
    if (item != nullptr) {
      CHECK(item->expected.empty());
      CHECK(item->explanation.find("未知终结符") != std::string::npos);
      CHECK(item->explanation.find("foo") != std::string::npos);
    }
  }

  // 8. 重复作答同一产生式（一次按编号、一次按右部）→ Extra。
  {
    const std::string mutated = append_line(base, "SELECT(Prog -> 'program' IDENT ';' Block EOF) = {program}");
    const HandcheckReport report = run_select(mutated, grammar);
    expect_single_error(report, "SELECT(#1)", CheckStatus::Extra);
    const HandcheckItem* item = find_non_ok_item(report);
    if (item != nullptr) CHECK(item->explanation.find("重复作答") != std::string::npos);
  }
}

TEST_CASE("文法核对：ll1_table 正向全量、写法等价变换、%rows 与 %conflicts") {
  const Grammar grammar = load_grammar();
  std::size_t conflict_count = 0;
  const std::size_t cells = nonempty_cell_count(grammar, &conflict_count);
  CHECK_EQ(conflict_count, std::size_t{1});
  const std::size_t expected_total = cells + 1;
  const std::string base = render_ll1_table(grammar);
  CHECK_EQ(line_count(base), expected_total);

  const HandcheckReport direct = run_ll1(base, grammar);
  CHECK(direct.passed);
  CHECK_EQ(direct.total, expected_total);
  CHECK_EQ(direct.ok_count, expected_total);
  CHECK(!direct.first_error.has_value());
  for (const HandcheckItem& item : direct.items) {
    CHECK(item.status == CheckStatus::Ok);
    CHECK(item.evidence.size() == 1);
    CHECK_EQ(item.evidence[0].view, std::string("grammar"));
    CHECK(item.evidence[0].keys.size() == 1);
  }
  const HandcheckItem* conflict_item = find_item(direct, "M[ElseOpt, else]");
  CHECK(conflict_item != nullptr);
  if (conflict_item != nullptr) {
    CHECK_EQ(conflict_item->expected, std::string("#33 | #34"));
    CHECK(conflict_item->explanation.find("悬空 else 冲突") != std::string::npos);
    CHECK(conflict_item->evidence[0].keys[0] == std::string("ll1:ElseOpt,else"));
  }

  // CRLF。
  const HandcheckReport crlf_report = run_ll1(to_crlf(base), grammar);
  CHECK(crlf_report.passed);
  CHECK_EQ(crlf_report.total, expected_total);

  // 冲突格两条候选顺序互换，允许尾随（冲突）或 conflict 注释。
  const std::string conflict_line = line_containing(base, "M[ElseOpt, else] = ");
  for (const std::string_view suffix : {" （冲突）", " conflict", "（冲突）"}) {
    const std::string swapped = replace_line_containing(
        base, "M[ElseOpt, else] = ",
        "M[ElseOpt, else] = #34 | #33" + std::string(suffix));
    const HandcheckReport report = run_ll1(swapped, grammar);
    CHECK(report.passed);
    CHECK_EQ(report.total, expected_total);
  }
  CHECK(conflict_line.find("#33 | #34") != std::string::npos);

  // 终结符列别名：IDENT 可写 id / identifier，INTEGER 可写 num / number（大小写不敏感）。
  for (const int variant : {0, 1}) {
    std::string alias = base;
    alias = replace_all(alias, ", IDENT] =", variant == 0 ? ", id] =" : ", identifier] =");
    alias = replace_all(alias, ", INTEGER] =", variant == 0 ? ", num] =" : ", number] =");
    CHECK(alias != base);
    const HandcheckReport report = run_ll1(alias, grammar);
    CHECK(report.passed);
    CHECK_EQ(report.total, expected_total);
  }

  // 本文法的 SELECT 集都不含 EOF，因此预测分析表没有 EOF 列。
  CHECK(base.find(", EOF]") == std::string::npos);

  // 单格用产生式原文（含 @动作）或省略 @动作 作答均可；冲突格两条原文用 | 分隔。
  {
    std::string mutated = replace_line_containing(
        base, "M[Prog, program] = ",
        "M[Prog, program] = Prog -> 'program' IDENT @program_begin ';' Block EOF @program_end");
    mutated = replace_line_containing(
        mutated, "M[Block, const] = ",
        "M[Block, const] = Block -> ConstOpt VarOpt ProcOpt Body");
    mutated = replace_line_containing(
        mutated, "M[ElseOpt, else] = ",
        "M[ElseOpt, else] = ElseOpt -> 'else' @if_else Statement | ElseOpt -> ε （冲突）");
    const HandcheckReport report = run_ll1(mutated, grammar);
    CHECK(report.passed);
    CHECK_EQ(report.total, expected_total);
  }

  // 注释与空行被忽略，%conflicts 接受 = 前缀。
  {
    const std::string commented =
        "# 注释\n// 注释\n\n" + replace_once(base, "%conflicts 1", "%conflicts = 1") + "\n";
    const HandcheckReport report = run_ll1(commented, grammar);
    CHECK(report.passed);
    CHECK_EQ(report.total, expected_total);
  }

  // 同一格重复写同一候选：去重后仍 Ok，并提示“重复写了 #1”。
  {
    const std::string duplicate =
        replace_line_containing(base, "M[Prog, program] = ", "M[Prog, program] = #1 | #1");
    const HandcheckReport report = run_ll1(duplicate, grammar);
    CHECK(report.passed);
    const HandcheckItem* item = find_item(report, "M[Prog, program]");
    CHECK(item != nullptr && item->status == CheckStatus::Ok);
    if (item != nullptr) CHECK(item->explanation.find("重复写了 #1") != std::string::npos);
  }

  // %rows Statement, ElseOpt：只核对这些行 + 冲突数。
  {
    std::string partial = "%rows Statement, ElseOpt\n";
    std::size_t row_items = 0;
    for (const std::string& line : line_list(base)) {
      if (line.starts_with("M[Statement, ") || line.starts_with("M[ElseOpt, ")) {
        partial += line + "\n";
        ++row_items;
      }
    }
    partial += "%conflicts 1\n";
    CHECK_EQ(row_items, std::size_t{10});
    const HandcheckReport report = run_ll1(partial, grammar);
    CHECK(report.passed);
    CHECK_EQ(report.total, std::size_t{11});
    CHECK_EQ(report.ok_count, std::size_t{11});
  }

  // %rows 过滤后未列出的行即使作答了也不核对、不算 Extra。
  {
    const std::string with_extra_rows = "%rows Statement\n" + base;
    const HandcheckReport report = run_ll1(with_extra_rows, grammar);
    CHECK(report.passed);
    CHECK_EQ(report.total, std::size_t{8});

    // 只核对 ElseOpt 行但漏写 %conflicts → 唯一错误是 Missing 冲突数。
    std::string missing_conflicts = "%rows ElseOpt\n";
    for (const std::string& line : line_list(base)) {
      if (line.starts_with("M[ElseOpt, ")) missing_conflicts += line + "\n";
    }
    const HandcheckReport missing_report = run_ll1(missing_conflicts, grammar);
    CHECK_EQ(missing_report.total, std::size_t{4});
    expect_single_error(missing_report, "冲突数", CheckStatus::Missing);
    const HandcheckItem* missing_item = find_item(missing_report, "冲突数");
    if (missing_item != nullptr) CHECK(missing_item->given.empty());
  }

  // 未写 %conflicts 行 → 冲突数 Missing（全量其它项仍 Ok）。
  {
    const std::string no_conflicts = remove_line_containing(base, "%conflicts 1");
    const HandcheckReport report = run_ll1(no_conflicts, grammar);
    CHECK_EQ(report.total, expected_total);
    expect_single_error(report, "冲突数", CheckStatus::Missing);
    const HandcheckItem* item = find_item(report, "冲突数");
    if (item != nullptr) {
      CHECK_EQ(item->expected, std::string("1"));
      CHECK(item->explanation.find("未作答") != std::string::npos);
    }
  }
}

TEST_CASE("文法核对：ll1_table 变异定位") {
  const Grammar grammar = load_grammar();
  const std::string base = render_ll1_table(grammar);
  const std::size_t expected_total = nonempty_cell_count(grammar) + 1;
  CHECK(run_ll1(base, grammar).passed);

  // 1. 冲突格只写一条候选 → Mismatch，解释悬空 else 冲突与优先规则。
  {
    const std::string mutated =
        replace_line_containing(base, "M[ElseOpt, else] = ", "M[ElseOpt, else] = #33");
    const HandcheckReport report = run_ll1(mutated, grammar);
    expect_single_error(report, "M[ElseOpt, else]", CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, "M[ElseOpt, else]");
    if (item != nullptr) {
      CHECK_EQ(item->expected, std::string("#33 | #34"));
      CHECK(item->explanation.find("缺少 #34") != std::string::npos);
      CHECK(item->explanation.find("悬空 else 冲突") != std::string::npos);
      CHECK(item->explanation.find("两条候选") != std::string::npos);
      CHECK(item->explanation.find("else 与最近的 then 配对") != std::string::npos);
    }
  }

  // 2. 格子填错产生式编号 → Mismatch。
  {
    const std::string mutated =
        replace_line_containing(base, "M[Prog, program] = ", "M[Prog, program] = #2");
    const HandcheckReport report = run_ll1(mutated, grammar);
    expect_single_error(report, "M[Prog, program]", CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, "M[Prog, program]");
    if (item != nullptr) {
      CHECK_EQ(item->expected, std::string("#1"));
      CHECK(item->explanation.find("缺少 #1") != std::string::npos);
      CHECK(item->explanation.find("多写了 #2") != std::string::npos);
    }
  }

  // 3. 填写空格子 → Extra。
  {
    const std::string mutated = append_line(base, "M[Factor, while] = #1");
    const HandcheckReport report = run_ll1(mutated, grammar);
    expect_single_error(report, "M[Factor, while]", CheckStatus::Extra);
    const HandcheckItem* item = find_item(report, "M[Factor, while]");
    if (item != nullptr) {
      CHECK(item->expected.empty());
      CHECK(item->explanation.find("空格子") != std::string::npos);
    }
  }

  // 4. 漏写非空格子 → Missing。
  {
    const std::string mutated = remove_line_containing(base, "M[Prog, program] = ");
    const HandcheckReport report = run_ll1(mutated, grammar);
    expect_single_error(report, "M[Prog, program]", CheckStatus::Missing);
    const HandcheckItem* item = find_item(report, "M[Prog, program]");
    if (item != nullptr) {
      CHECK_EQ(item->expected, std::string("#1"));
      CHECK(item->given.empty());
      CHECK(item->explanation.find("未作答") != std::string::npos);
    }
  }

  // 5. 未知终结符 → Extra。
  {
    const std::string mutated = append_line(base, "M[Factor, foo] = #1");
    const HandcheckReport report = run_ll1(mutated, grammar);
    expect_single_error(report, "M[Factor, foo]", CheckStatus::Extra);
    const HandcheckItem* item = find_item(report, "M[Factor, foo]");
    if (item != nullptr) {
      CHECK(item->explanation.find("未知终结符") != std::string::npos);
      CHECK(item->explanation.find("foo") != std::string::npos);
    }
  }

  // 6. 格式错误行 → Mismatch（第 N 行）。
  {
    const std::string mutated = append_line(base, "M[Factor, IDENT = #1");
    const HandcheckReport report = run_ll1(mutated, grammar);
    const std::string label = "第 " + std::to_string(line_count(base) + 1) + " 行";
    expect_single_error(report, label, CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, label);
    if (item != nullptr) {
      CHECK(item->expected.find("M[") != std::string::npos);
      CHECK(item->explanation.starts_with("格式错误："));
      CHECK(item->explanation.find("正确示例") != std::string::npos);
    }
  }

  // 7. %conflicts 0 → Mismatch（冲突数应为 1）。
  {
    const std::string mutated = replace_once(base, "%conflicts 1", "%conflicts 0");
    const HandcheckReport report = run_ll1(mutated, grammar);
    expect_single_error(report, "冲突数", CheckStatus::Mismatch);
    const HandcheckItem* item = find_item(report, "冲突数");
    if (item != nullptr) {
      CHECK_EQ(item->expected, std::string("1"));
      CHECK_EQ(item->given, std::string("%conflicts 0"));
      CHECK(item->explanation.find("悬空 else") != std::string::npos);
    }
  }

  // 8. 未知非终结符 → Extra。
  {
    const std::string mutated = append_line(base, "M[Foo, IDENT] = #1");
    const HandcheckReport report = run_ll1(mutated, grammar);
    expect_single_error(report, "M[Foo, IDENT]", CheckStatus::Extra);
    const HandcheckItem* item = find_item(report, "M[Foo, IDENT]");
    if (item != nullptr) CHECK(item->explanation.find("未知非终结符") != std::string::npos);
  }

  // 9. 产生式编号越界 → Extra。
  {
    const std::string mutated = append_line(base, "M[Prog, program] = #70");
    const HandcheckReport report = run_ll1(mutated, grammar);
    expect_single_error(report, "M[Prog, program]", CheckStatus::Extra);
    const HandcheckItem* item = find_non_ok_item(report);
    if (item != nullptr) CHECK(item->explanation.find("越界") != std::string::npos);
  }

  // 10. 漏写整行后其余项仍全对，total 不变。
  {
    const std::string mutated = remove_line_containing(base, "M[Factor, (] = ");
    const HandcheckReport report = run_ll1(mutated, grammar);
    CHECK_EQ(report.total, expected_total);
    expect_single_error(report, "M[Factor, (]", CheckStatus::Missing);
  }
}

TEST_CASE("文法核对：注册表内置 9 项、handcheck 直通、JSON 结构与依赖方向守护") {
  CheckerRegistry registry;
  const auto names = registry.list_checkers();
  CHECK_EQ(names.size(), std::size_t{9});
  for (const std::string_view name : {"quad", "backpatch", "symtab", "xref", "frame", "forms",
                                      "first_follow", "select", "ll1_table"}) {
    CHECK(registry.find_checker(name) != nullptr);
  }

  // 从仓库根目录加载课程文法，不需要手动注册 first_follow/select/ll1_table。
  const CwdGuard cwd_guard;
  std::filesystem::current_path(repo_root());
  const Grammar grammar = load_grammar();

  const auto fact = p5_test::compile_fixture("fact_recursive", Profile::Basic);

  const HandcheckReport ff_report = handcheck("first_follow", render_first_follow(grammar), fact);
  CHECK(ff_report.passed);
  CHECK(ff_report.profile == Profile::Basic);
  CHECK_EQ(ff_report.total, std::size_t{70});
  CHECK(!ff_report.first_error.has_value());

  const HandcheckReport select_report = handcheck("select", render_select(grammar), fact);
  CHECK(select_report.passed);
  CHECK(select_report.profile == Profile::Basic);
  CHECK_EQ(select_report.total, std::size_t{69});

  const std::string ll1_answer = render_ll1_table(grammar);
  const HandcheckReport ll1_report = handcheck("ll1_table", ll1_answer, fact);
  CHECK(ll1_report.passed);
  CHECK(ll1_report.profile == Profile::Basic);
  const std::size_t expected_total = nonempty_cell_count(grammar) + 1;
  CHECK_EQ(ll1_report.total, expected_total);

  // 转 handcheck_json 做结构断言。
  const std::string json = handcheck_json(ll1_report);
  const std::string json_prefix = "{\"version\":1,\"profile\":\"basic\",\"handcheck\":{\"total\":" +
                                  std::to_string(expected_total) + ",\"ok_count\":" +
                                  std::to_string(expected_total) + ",\"passed\":true,\"first_error\":null";
  CHECK(json.starts_with(json_prefix));
  CHECK(json.find("\"status\":\"ok\"") != std::string::npos);
  CHECK(json.find("\"evidence\":[{\"view\":\"grammar\",\"keys\":[\"ll1:ElseOpt,else\"],\"ranges\":[],\"prov\":[]}]") !=
        std::string::npos);
  CHECK(json.find("\"item\":\"冲突数\",\"status\":\"ok\",\"expected\":\"1\",\"given\":\"%conflicts 1\"") !=
        std::string::npos);

  // 反例：少了候选，json 中体现 mismatch 与 first_error。
  const std::string bad = replace_line_containing(ll1_answer, "M[ElseOpt, else] = ",
                                                  "M[ElseOpt, else] = #33");
  const HandcheckReport bad_report = handcheck("ll1_table", bad, fact);
  CHECK(!bad_report.passed);
  const std::string bad_json = handcheck_json(bad_report);
  CHECK(bad_json.find("\"passed\":false,\"first_error\":\"M[ElseOpt, else]\"") != std::string::npos);
  CHECK(bad_json.find("\"status\":\"mismatch\"") != std::string::npos);

  // 依赖方向守护：src/grammar 中不得出现任何 include quiz 的语句。
  const std::filesystem::path grammar_dir = repo_root() / "src" / "grammar";
  std::size_t scanned = 0;
  for (const auto& entry : std::filesystem::directory_iterator(grammar_dir)) {
    if (!entry.is_regular_file()) continue;
    const auto ext = entry.path().extension().string();
    if (ext != ".cpp" && ext != ".hpp") continue;
    ++scanned;
    const std::string source = read_text(entry.path());
    for (const std::string& line : line_list(source)) {
      const std::string trimmed = trim_copy(line);
      if (trimmed.starts_with("#include")) {
        CHECK(trimmed.find("quiz") == std::string::npos);
      }
    }
  }
  CHECK(scanned >= 4);

  // load_course_grammar：向上查找、PL0_GRAMMAR 优先与失败提示。
  {
    const EnvGuard env_guard("PL0_GRAMMAR");
    unset_env("PL0_GRAMMAR");

    std::filesystem::current_path(repo_root() / "tests" / "unit");
    Grammar nested;
    std::string error;
    CHECK(load_course_grammar(nested, error));
    CHECK_EQ(nested.nonterminals().size(), std::size_t{35});
    CHECK_EQ(nested.productions().size(), std::size_t{69});

    std::filesystem::current_path(std::filesystem::temp_directory_path());
    set_env("PL0_GRAMMAR", (repo_root() / "grammar" / "pl0.grammar").string());
    Grammar from_env;
    error.clear();
    CHECK(load_course_grammar(from_env, error));
    CHECK_EQ(from_env.productions().size(), std::size_t{69});

    set_env("PL0_GRAMMAR", (repo_root() / "grammar" / "no_such.grammar").string());
    Grammar missing;
    error.clear();
    CHECK(!load_course_grammar(missing, error));
    CHECK(error.find("请在仓库内运行或设置 PL0_GRAMMAR") != std::string::npos);
  }
}
