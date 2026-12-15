// tests/unit/test_railroad.cpp —— EBNF 铁路图（pl0 grammar --railroad）单元测试。

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "../../src/grammar/command.hpp"
#include "../../src/grammar/grammar.hpp"
#include "../../src/grammar/railroad.hpp"
#include "../../src/grammar/syntax_error.hpp"
#include "check.hpp"

namespace {

using namespace pl0::grammar;

std::string xml_escape_for_check(std::string_view text) {
  std::string out;
  for (const char ch : text) {
    switch (ch) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&#39;"; break;
      default: out.push_back(ch); break;
    }
  }
  return out;
}

/// 轻量 XML 合法性检查：校验起止声明、viewBox、纯 LF、标签栈平衡与文本内无裸 '<'/'&'。
bool check_basic_svg_xml(std::string_view svg) {
  if (svg.find('\r') != std::string_view::npos) return false;
  if (svg.rfind("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg ", 0) != 0) return false;
  if (svg.size() < 7 || svg.substr(svg.size() - 7) != "</svg>\n") return false;
  if (svg.find("viewBox=\"0 0 ") == std::string_view::npos) return false;

  std::vector<std::string> stack;
  std::size_t pos = 0;
  while (pos < svg.size()) {
    const std::size_t lt = svg.find('<', pos);
    const std::string_view text_chunk =
        (lt == std::string_view::npos) ? svg.substr(pos) : svg.substr(pos, lt - pos);
    // 校验文本节点中的 & 必须是实体引用
    for (std::size_t i = 0; i < text_chunk.size(); ++i) {
      if (text_chunk[i] == '&') {
        const std::size_t semi = text_chunk.find(';', i + 1);
        if (semi == std::string_view::npos || semi - i > 8) return false;
      }
    }
    if (lt == std::string_view::npos) break;
    const std::size_t gt = svg.find('>', lt + 1);
    if (gt == std::string_view::npos) return false;
    const std::string_view inner = svg.substr(lt + 1, gt - lt - 1);
    if (inner.empty()) return false;
    if (inner.front() == '?' || inner.front() == '!') {
      pos = gt + 1;
      continue;
    }
    const bool closing = (inner.front() == '/');
    const bool self_closing = (!closing && inner.back() == '/');
    const std::size_t name_start = closing ? 1 : 0;
    std::size_t name_end = name_start;
    while (name_end < inner.size() && inner[name_end] != ' ' && inner[name_end] != '\t' &&
           inner[name_end] != '\n' && inner[name_end] != '/') {
      ++name_end;
    }
    const std::string tag(inner.substr(name_start, name_end - name_start));
    if (tag.empty()) return false;
    if (closing) {
      if (stack.empty() || stack.back() != tag) return false;
      stack.pop_back();
    } else if (!self_closing) {
      stack.push_back(tag);
    }
    pos = gt + 1;
  }
  return stack.empty();
}

std::string read_binary_file(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

struct ScopedCwd {
  std::filesystem::path original;
  bool valid = false;
  explicit ScopedCwd(const std::filesystem::path& target) {
    std::error_code ec;
    original = std::filesystem::current_path(ec);
    if (!ec) {
      std::filesystem::current_path(target, ec);
      valid = !ec;
    }
  }
  ~ScopedCwd() {
    if (valid) {
      std::error_code ec;
      std::filesystem::current_path(original, ec);
    }
  }
};

}  // namespace

TEST_CASE("铁路图：同一文法连续两次生成逐字节完全一致") {
  const Grammar& grammar = strict_grammar();
  const RailroadCollection first = build_railroad_collection(grammar);
  const RailroadCollection second = build_railroad_collection(grammar);

  CHECK_EQ(first.diagrams.size(), grammar.nonterminals().size());
  CHECK_EQ(first.diagrams.size(), second.diagrams.size());
  CHECK_EQ(first.overview_svg, second.overview_svg);
  CHECK_EQ(first.index_markdown, second.index_markdown);
  for (std::size_t i = 0; i < first.diagrams.size(); ++i) {
    CHECK_EQ(first.diagrams[i].name, second.diagrams[i].name);
    CHECK_EQ(first.diagrams[i].ebnf_text, second.diagrams[i].ebnf_text);
    CHECK_EQ(first.diagrams[i].svg, second.diagrams[i].svg);
  }
}

TEST_CASE("铁路图：严格文法全部非终结符与每条产生式符号 100% 覆盖") {
  const Grammar& grammar = strict_grammar();
  const RailroadCollection collection = build_railroad_collection(grammar);

  CHECK_EQ(collection.diagrams.size(), std::size_t{35});

  std::map<std::string, const RailroadDiagram*> by_name;
  for (std::size_t i = 0; i < collection.diagrams.size(); ++i) {
    const RailroadDiagram& diag = collection.diagrams[i];
    CHECK_EQ(diag.name, grammar.nonterminals()[i]);
    CHECK_EQ(diag.nonterm_id, static_cast<std::uint16_t>(i + 1));
    CHECK(diag.width > 0);
    CHECK(diag.height > 0);
    by_name[diag.name] = &diag;
  }

  // 逐条产生式验证：右部每个终结符都在左部图里出现，每个非终结符要么直接渲染要么在折叠清单并有独立图。
  std::set<std::string> all_rendered_terminals;
  for (const Production& prod : grammar.productions()) {
    const auto it = by_name.find(prod.lhsName);
    CHECK(it != by_name.end());
    if (it == by_name.end()) continue;
    const RailroadDiagram& diag = *it->second;

    for (const Symbol& sym : prod.rhs) {
      if (sym.kind == Symbol::Kind::Action) continue;
      if (sym.kind == Symbol::Kind::Terminal) {
        const bool in_meta = std::find(diag.terminals_rendered.begin(),
                                       diag.terminals_rendered.end(),
                                       sym.text) != diag.terminals_rendered.end();
        CHECK(in_meta);
        const std::string escaped = ">" + xml_escape_for_check(sym.text) + "</text>";
        CHECK(diag.svg.find(escaped) != std::string::npos);
        all_rendered_terminals.insert(sym.text);
      } else if (sym.kind == Symbol::Kind::Nonterminal) {
        // 自身右递归已在 Arden 化简中转为环路；其余非终结符必直接渲染或登记在 collapsed_rules 中。
        if (sym.text == prod.lhsName) {
          CHECK(diag.has_loop);
        } else {
          const bool direct = std::find(diag.nonterms_rendered.begin(),
                                        diag.nonterms_rendered.end(),
                                        sym.text) != diag.nonterms_rendered.end();
          const bool collapsed = std::find(diag.collapsed_rules.begin(), diag.collapsed_rules.end(),
                                           sym.text) != diag.collapsed_rules.end();
          CHECK(direct || collapsed);
          CHECK(by_name.count(sym.text) == std::size_t{1});
        }
      }
    }
  }

  // 严格文法全部 33 个终结符都出现在生成的语法图集合中。
  CHECK_EQ(all_rendered_terminals.size(), grammar.terminals().size());
}

TEST_CASE("铁路图：尾递归与可选规则已还原为 EBNF 重复环与可选旁路") {
  const RailroadCollection collection = build_railroad_collection(strict_grammar());
  std::map<std::string, const RailroadDiagram*> by_name;
  for (const RailroadDiagram& diag : collection.diagrams) by_name[diag.name] = &diag;

  const std::vector<std::string> must_have_loop = {
      "Block",     "ConstOpt",      "ConstTail", "VarOpt",        "VarTail",   "ProcOpt",
      "ProcTail",  "ProcItem",      "FormalOpt", "FormalTail",    "Body",      "StatementTail",
      "Statement", "ActualOpt",     "ActualTail","ReadTail",      "WriteTail", "Exp",
      "AddTail",   "Term",          "MulTail",
  };
  for (const std::string& name : must_have_loop) {
    CHECK(by_name.count(name) == std::size_t{1});
    if (by_name.count(name) == 0) continue;
    const RailroadDiagram& diag = *by_name[name];
    CHECK(diag.has_loop);
    CHECK(diag.svg.find("data-ebnf=\"loop\"") != std::string::npos);
  }

  const std::vector<std::string> must_have_optional = {
      "Block",     "ConstOpt", "VarOpt",    "ProcOpt",   "ProcItem",
      "FormalOpt", "Statement","ElseOpt",   "ActualOpt", "Exp",
      "SignOpt",
  };
  for (const std::string& name : must_have_optional) {
    CHECK(by_name.count(name) == std::size_t{1});
    if (by_name.count(name) == 0) continue;
    const RailroadDiagram& diag = *by_name[name];
    CHECK(diag.has_optional);
    CHECK(diag.svg.find("data-ebnf=\"optional\"") != std::string::npos);
  }

  // 核对 Statement 保持大纲 7 条并列分支（while 不被误提为前置环）。
  CHECK(by_name.count("Statement") == std::size_t{1});
  if (by_name.count("Statement") == 1) {
    const std::string& stmt_ebnf = by_name["Statement"]->ebnf_text;
    CHECK(stmt_ebnf.find("'while' Condition 'do' Statement") != std::string::npos);
    CHECK(stmt_ebnf.find("'if' Condition 'then' Statement [ 'else' Statement ]") != std::string::npos);
    CHECK(stmt_ebnf.find("'read' '(' IDENT { ',' IDENT } ')'") != std::string::npos);
    CHECK(stmt_ebnf.find("'write' '(' Exp { ',' Exp } ')'") != std::string::npos);
  }
}

TEST_CASE("铁路图：全部 SVG 满足 XML 合法性与特殊字符转义") {
  const RailroadCollection collection = build_railroad_collection(strict_grammar());
  CHECK(check_basic_svg_xml(collection.overview_svg));
  for (const RailroadDiagram& diag : collection.diagrams) {
    CHECK(check_basic_svg_xml(diag.svg));
    // A4 正文宽 160mm（约 453.54pt）等比缩放后，13px 正文等效字号必须 >= 6.0pt。
    const double equiv_pt = 13.0 * (453.54 / static_cast<double>(diag.width));
    CHECK(equiv_pt >= 6.0);
    if (diag.name == "RelOp") {
      CHECK(diag.svg.find("&lt;&gt;") != std::string::npos);
      CHECK(diag.svg.find("&lt;=") != std::string::npos);
      CHECK(diag.svg.find("&gt;=") != std::string::npos);
      CHECK(diag.svg.find(">&lt;<") != std::string::npos);
      CHECK(diag.svg.find(">&gt;<") != std::string::npos);
    }
  }
}

TEST_CASE("铁路图：仓库外临时目录可直接执行生成且写出结果逐字节一致") {
  std::error_code ec;
#ifdef _WIN32
  const long pid = static_cast<long>(_getpid());
#else
  const long pid = static_cast<long>(getpid());
#endif
  const std::filesystem::path tmp_root = std::filesystem::temp_directory_path(ec) /
                                         ("pl0_railroad_test_outside_" + std::to_string(pid));
  CHECK(!ec);
  std::filesystem::remove_all(tmp_root, ec);
  std::filesystem::create_directories(tmp_root, ec);
  CHECK(!ec);

  const std::filesystem::path out_a = tmp_root / "run_a";
  const std::filesystem::path out_b = tmp_root / "run_b";

  {
    ScopedCwd guard(tmp_root);
    CHECK(guard.valid);

    const RailroadCollection col = build_railroad_collection(strict_grammar());
    std::string err;
    CHECK(write_railroad_directory(col, out_a, err));

    const int rc = run_grammar_command({"--railroad", "-o", out_b.string()});
    CHECK_EQ(rc, 0);
  }

  CHECK(std::filesystem::exists(out_a / "overview.svg"));
  CHECK(std::filesystem::exists(out_b / "overview.svg"));
  CHECK_EQ(read_binary_file(out_a / "overview.svg"), read_binary_file(out_b / "overview.svg"));
  CHECK_EQ(read_binary_file(out_a / "index.md"), read_binary_file(out_b / "index.md"));
  for (const std::string& name : strict_grammar().nonterminals()) {
    const std::filesystem::path fa = out_a / (name + ".svg");
    const std::filesystem::path fb = out_b / (name + ".svg");
    CHECK(std::filesystem::exists(fa));
    CHECK(std::filesystem::exists(fb));
    CHECK_EQ(read_binary_file(fa), read_binary_file(fb));
  }

  std::filesystem::remove_all(tmp_root, ec);
}
