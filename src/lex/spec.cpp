// src/lex/spec.cpp —— 严格模式记号的正规式表、生成的 DFA 与手写 DFA 的转录。

#include "spec.hpp"

#include <array>
#include <sstream>

#include "pl0/token.hpp"

namespace pl0::lex {
namespace {

using K = TokenKind;

constexpr int kind_label(K kind) {
  return kLabelKindBase + static_cast<int>(kind);
}

/// 一条 DFA 的构造器：先按状态号画边，最后统一补死状态。
struct Builder {
  Dfa dfa;

  int add(AcceptMask mask = 0) {
    dfa.go.emplace_back();
    dfa.go.back().fill(-1);
    dfa.accept.push_back(mask);
    return dfa.size() - 1;
  }

  void on(int from, char ch, int to) {
    dfa.go[static_cast<std::size_t>(from)][static_cast<std::size_t>(
        static_cast<unsigned char>(ch))] = to;
  }

  void on_range(int from, char lo, char hi, int to) {
    for (int ch = static_cast<unsigned char>(lo); ch <= static_cast<unsigned char>(hi); ++ch) {
      dfa.go[static_cast<std::size_t>(from)][static_cast<std::size_t>(ch)] = to;
    }
  }

  /// 补死状态并返回成品。
  Dfa finish(int start) {
    const int sink = add(0);
    dfa.sink = sink;
    dfa.start = start;
    for (auto& row : dfa.go) {
      for (auto& to : row) {
        if (to < 0) to = sink;
      }
    }
    for (auto& to : dfa.go[static_cast<std::size_t>(sink)]) to = sink;
    return std::move(dfa);
  }
};

}  // namespace

const std::vector<TokenSpec>& strict_spec() {
  static const std::vector<TokenSpec> spec = {
      {kLabelWord, "Word", "[A-Za-z][A-Za-z0-9]*"},
      {kLabelNumber, "Number", "[0-9]+"},
      {kind_label(K::Plus), "Plus", "\\+"},
      {kind_label(K::Minus), "Minus", "\\-"},
      {kind_label(K::Star), "Star", "\\*"},
      {kind_label(K::Slash), "Slash", "/"},
      {kind_label(K::Eq), "Eq", "="},
      {kind_label(K::Ne), "Ne", "<>"},
      {kind_label(K::Lt), "Lt", "<"},
      {kind_label(K::Le), "Le", "<="},
      {kind_label(K::Gt), "Gt", ">"},
      {kind_label(K::Ge), "Ge", ">="},
      {kind_label(K::Assign), "Assign", ":="},
      {kind_label(K::LParen), "LParen", "\\("},
      {kind_label(K::RParen), "RParen", "\\)"},
      {kind_label(K::Comma), "Comma", ","},
      {kind_label(K::Semicolon), "Semicolon", ";"},
  };
  return spec;
}

Nfa strict_nfa() {
  Nfa nfa;
  std::vector<int> entries;
  for (const TokenSpec& item : strict_spec()) {
    RegexNode node;
    std::string error;
    if (!parse_regex(item.regex, node, error)) continue;  // 正规式表是本仓库常量，不会失败
    const Frag frag = compile_into(node, nfa);
    nfa.accept[static_cast<std::size_t>(frag.end)] |= label_bit(item.label);
    entries.push_back(frag.start);
  }
  const int start = nfa.add_state();
  for (const int entry : entries) nfa.add_epsilon(start, entry);
  nfa.start = start;
  return nfa;
}

Dfa generated_dfa() {
  const Nfa nfa = strict_nfa();
  return minimize(subset_construct(nfa, "生成的最小 DFA"), "生成的最小 DFA");
}

// 手写状态图的转录（lexer.cpp：match_symbol 的超前搜索 + scan_word/scan_integer）。
// 每个终态只描一个终态标记，与正规式表那边的粗标签一一对应。
// fault 非空时故意改错，用来演示等价性判定能抓到差异（见 hand_dfa_with_fault）。
Dfa build_hand_dfa(std::string_view fault) {
  Builder builder;
  const bool drop_lt_eq = fault == "lt-lookahead";
  const bool colon_accepts = fault == "colon-assign";

  const int start = builder.add();
  const int word = builder.add(label_bit(kLabelWord));
  const int number = builder.add(label_bit(kLabelNumber));

  // 单字符运算符/界符：读到就收，各占一个终态。
  struct Single {
    char ch;
    K kind;
  };
  const std::array<Single, 9> singles{{
      {'+', K::Plus},  {'-', K::Minus}, {'*', K::Star},      {'/', K::Slash}, {'=', K::Eq},
      {'(', K::LParen}, {')', K::RParen}, {',', K::Comma},   {';', K::Semicolon},
  }};
  for (const Single& item : singles) {
    const int accept = builder.add(label_bit(kind_label(item.kind)));
    builder.on(start, item.ch, accept);
  }

  // 需要超前一个字节的三族：< <= <>、> >=、: :=。
  const int lt = builder.add(label_bit(kind_label(K::Lt)));
  const int le = builder.add(label_bit(kind_label(K::Le)));
  const int ne = builder.add(label_bit(kind_label(K::Ne)));
  builder.on(start, '<', lt);
  if (!drop_lt_eq) builder.on(lt, '=', le);
  builder.on(lt, '>', ne);

  const int gt = builder.add(label_bit(kind_label(K::Gt)));
  const int ge = builder.add(label_bit(kind_label(K::Ge)));
  builder.on(start, '>', gt);
  builder.on(gt, '=', ge);

  // 孤立冒号不是合法单词（E1002）；改错版本把它当成赋值符。
  const int colon = builder.add(colon_accepts ? label_bit(kind_label(K::Assign)) : 0);
  const int assign = builder.add(label_bit(kind_label(K::Assign)));
  builder.on(start, ':', colon);
  builder.on(colon, '=', assign);

  // 标识符与整数：字母/数字自环取最长单词。
  builder.on_range(start, 'A', 'Z', word);
  builder.on_range(start, 'a', 'z', word);
  builder.on_range(start, '0', '9', number);
  builder.on_range(word, 'A', 'Z', word);
  builder.on_range(word, 'a', 'z', word);
  builder.on_range(word, '0', '9', word);
  builder.on_range(number, '0', '9', number);

  builder.dfa.name = fault.empty() ? "手写状态图转录" : "手写状态图（故意改错：" + std::string(fault) + "）";
  return builder.finish(start);
}

Dfa hand_dfa() { return build_hand_dfa({}); }

Dfa hand_dfa_with_fault(std::string_view fault) { return build_hand_dfa(fault); }

std::string_view label_name_of(int label) {
  if (label == kLabelWord) return "Word";
  if (label == kLabelNumber) return "Number";
  const int kind = label - kLabelKindBase;
  if (kind < 0 || kind >= static_cast<int>(K::Count_)) return "?";
  return token_kind_name(static_cast<K>(kind));
}

std::string spec_table_text() {
  std::ostringstream out;
  out << "记号\t正规式\t接受标记位\n";
  for (const TokenSpec& item : strict_spec()) {
    out << item.name << '\t' << item.regex << '\t' << item.label << '\n';
  }
  return out.str();
}

}  // namespace pl0::lex
