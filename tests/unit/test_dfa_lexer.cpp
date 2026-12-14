// tests/unit/test_dfa_lexer.cpp —— 正规式→NFA→DFA→最小 DFA、等价性判定、表驱动词法器。
//
// 三条验收线（分工 §3-A「课程算法完美实现」「独创点⑪」「完成标准」）：
//   1. 由正规式表算出的最小 DFA，与手写状态图转录的 DFA **识别同一语言**
//      （乘积自动机判定，不等时给最短反例）；
//   2. 故意改错的手写 DFA 必须被判为不等价，并给出最短反例串；
//   3. 表驱动词法器对全部用例与手写词法器的 Token 序列逐条相同，
//      错误输入报同一条诊断（编号 + 行列）。

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../src/lex/automaton.hpp"
#include "../../src/lex/dfa_lexer.hpp"
#include "../../src/lex/lexer.hpp"
#include "../../src/lex/regex.hpp"
#include "../../src/lex/spec.hpp"
#include "check.hpp"

namespace {

using namespace pl0;
using namespace pl0::lex;

class CollectedDiags final : public DiagSink {
 public:
  void report(Diag diag) override { items.push_back(std::move(diag)); }
  std::vector<Diag> items;
};

std::string read_text(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>{input}, {}};
}

/// 手写词法器扫完全部 Token（含 EOF）。名字表随调用方传入以比较属性值。
std::vector<Token> hand_tokens(std::string_view source, NameTable& names,
                               std::vector<Diag>& diags) {
  CollectedDiags sink;
  Lexer lexer(source, names, sink);
  std::vector<Token> tokens;
  for (;;) {
    Token token = lexer.next();
    const bool done = token.kind == TokenKind::Eof;
    tokens.push_back(std::move(token));
    if (done) break;
  }
  diags = sink.items;
  return tokens;
}

std::vector<Token> dfa_tokens(std::string_view source, NameTable& names, std::vector<Diag>& diags) {
  const Dfa dfa = generated_dfa();
  CollectedDiags sink;
  DfaLexer lexer(dfa, source, names, sink);
  std::vector<Token> tokens;
  for (;;) {
    Token token = lexer.next();
    const bool done = token.kind == TokenKind::Eof;
    tokens.push_back(std::move(token));
    if (done) break;
  }
  diags = sink.items;
  return tokens;
}

void check_same_tokens(std::string_view source, const char* what) {
  NameTable hand_names;
  NameTable dfa_names;
  std::vector<Diag> hand_diags;
  std::vector<Diag> dfa_diags;
  const auto expected = hand_tokens(source, hand_names, hand_diags);
  const auto actual = dfa_tokens(source, dfa_names, dfa_diags);

  CHECK_EQ(actual.size(), expected.size());
  const auto count = std::min(actual.size(), expected.size());
  for (std::size_t i = 0; i < count; ++i) {
    CHECK(actual[i].kind == expected[i].kind);          // what：出错的用例名
    CHECK_EQ(std::string(actual[i].lexeme), std::string(expected[i].lexeme));
    CHECK_EQ(actual[i].value, expected[i].value);
    CHECK_EQ(actual[i].range.begin.line, expected[i].range.begin.line);
    CHECK_EQ(actual[i].range.begin.col, expected[i].range.begin.col);
    CHECK_EQ(actual[i].range.end.offset, expected[i].range.end.offset);
    if (actual[i].kind != expected[i].kind || actual[i].lexeme != expected[i].lexeme) {
      std::cerr << "  用例 " << what << " 第 " << i << " 个 Token 不一致\n";
    }
  }

  CHECK_EQ(dfa_diags.size(), hand_diags.size());
  const auto diag_count = std::min(dfa_diags.size(), hand_diags.size());
  for (std::size_t i = 0; i < diag_count; ++i) {
    CHECK_EQ(dfa_diags[i].code, hand_diags[i].code);
    CHECK_EQ(dfa_diags[i].range.begin.line, hand_diags[i].range.begin.line);
    CHECK_EQ(dfa_diags[i].range.begin.col, hand_diags[i].range.begin.col);
  }
}

/// tests/cases/**/prog.pl0 全部用例。
std::vector<std::filesystem::path> corpus() {
  std::vector<std::filesystem::path> files;
  const auto root = std::filesystem::path(__FILE__).parent_path().parent_path() / "cases";
  std::error_code error;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(root, error)) {
    if (!entry.is_regular_file()) continue;
    if (entry.path().filename() == "prog.pl0") files.push_back(entry.path());
  }
  std::sort(files.begin(), files.end());
  return files;
}

}  // namespace

TEST_CASE("词法 DFA：正规式→NFA→子集构造→最小化，最小 DFA 与手写状态图等价") {
  const Dfa subset = subset_construct(strict_nfa(), "子集构造");
  const Dfa minimal = minimize(subset, "最小");
  const Dfa hand = hand_dfa();

  // 最小化确实减少了状态，且与最小化之前等价。
  CHECK(minimal.live_states() <= subset.live_states());
  std::string witness;
  CHECK(equivalent(subset, minimal, &witness));

  // 核心命题：生成的最小 DFA 与手写状态图识别同一语言。
  CHECK(equivalent(minimal, hand, &witness));
  CHECK(witness.empty());
  CHECK_EQ(minimal.live_states(), hand.live_states());
}

TEST_CASE("词法 DFA：故意改错的手写 DFA 被判不等价，并给出最短反例") {
  const Dfa generated = generated_dfa();

  std::string witness;
  CHECK(!equivalent(generated, hand_dfa_with_fault("lt-lookahead"), &witness));
  CHECK_EQ(witness, std::string("<="));

  CHECK(!equivalent(generated, hand_dfa_with_fault("colon-assign"), &witness));
  CHECK_EQ(witness, std::string(":"));
}

TEST_CASE("词法 DFA：正规式表覆盖全部严格模式记号（逐个样词走通）") {
  const Dfa dfa = generated_dfa();

  struct Sample {
    std::string_view text;
    int label;
  };
  const Sample samples[] = {
      {"abc", kLabelWord},   {"x1", kLabelWord},      {"Program", kLabelWord},
      {"123", kLabelNumber}, {"+", kLabelKindBase + static_cast<int>(TokenKind::Plus)},
      {"-", kLabelKindBase + static_cast<int>(TokenKind::Minus)},
      {"*", kLabelKindBase + static_cast<int>(TokenKind::Star)},
      {"/", kLabelKindBase + static_cast<int>(TokenKind::Slash)},
      {"=", kLabelKindBase + static_cast<int>(TokenKind::Eq)},
      {"<>", kLabelKindBase + static_cast<int>(TokenKind::Ne)},
      {"<", kLabelKindBase + static_cast<int>(TokenKind::Lt)},
      {"<=", kLabelKindBase + static_cast<int>(TokenKind::Le)},
      {">", kLabelKindBase + static_cast<int>(TokenKind::Gt)},
      {">=", kLabelKindBase + static_cast<int>(TokenKind::Ge)},
      {":=", kLabelKindBase + static_cast<int>(TokenKind::Assign)},
      {"(", kLabelKindBase + static_cast<int>(TokenKind::LParen)},
      {")", kLabelKindBase + static_cast<int>(TokenKind::RParen)},
      {",", kLabelKindBase + static_cast<int>(TokenKind::Comma)},
      {";", kLabelKindBase + static_cast<int>(TokenKind::Semicolon)},
  };
  for (const Sample& sample : samples) {
    const int state = dfa.run(sample.text);
    CHECK(dfa.accept_of(state) != 0);
    CHECK_EQ(first_label(dfa.accept_of(state)), sample.label);
  }

  // 反例：不是单词的串必须被拒绝。
  for (const std::string_view text : {std::string_view(":"), std::string_view("@"),
                                      std::string_view("!"), std::string_view("1x")}) {
    CHECK(!dfa.accepts(text));
  }
}

TEST_CASE("词法 DFA：表驱动词法器与手写词法器对全部用例逐 Token 相同") {
  const auto files = corpus();
  CHECK(files.size() >= 20);
  for (const auto& file : files) {
    const std::string source = read_text(file);
    check_same_tokens(source, file.string().c_str());
  }
}

TEST_CASE("词法 DFA：非法字符、孤立冒号、整数越界两侧报同一条诊断") {
  check_same_tokens("program p;\nvar x\nbegin\n  x := 1 @ 2\nend\n", "非法字符");
  check_same_tokens("program p;\nvar x\nbegin\n  x : 1\nend\n", "孤立冒号");
  check_same_tokens("program p;\nconst n = 99999999999;\nbegin\n  write(n)\nend\n", "整数越界");
  check_same_tokens("", "空文件");
  check_same_tokens("   \r\n\t  ", "只有空白");
  check_same_tokens("x:=1;y<=2;z<>3;w>=4\n", "四个双字符运算符连写");
}

TEST_CASE("词法 DFA：正规式解析失败时报错且不崩") {
  const std::string_view bad[] = {"(a", "[a-", "*a", "a)", "[^]"};
  for (const std::string_view text : bad) {
    RegexNode node;
    std::string error;
    CHECK(!parse_regex(text, node, error));
    CHECK(!error.empty());
  }

  // 合法写法：区间、取反、转义、闭包组合都能解析出非空 NFA。
  RegexNode node;
  std::string error;
  CHECK(parse_regex("[A-Za-z_][A-Za-z0-9_]*", node, error));
  CHECK(error.empty());
  const Nfa nfa = compile_regex(node);
  CHECK(nfa.size() > 3);
}
