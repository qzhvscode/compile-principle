// src/lex/regex.cpp —— 正规式的递归下降解析与 Thompson 构造。

#include "regex.hpp"

#include <cstdio>

namespace pl0::lex {
namespace {

/// 字符集写法里需要转义的元字符。
bool is_meta(char ch) {
  switch (ch) {
    case '|': case '*': case '+': case '?': case '(':
    case ')': case '[': case ']': case '.': case '\\':
      return true;
    default:
      return false;
  }
}

int hex_value(char ch) {
  if (ch >= '0' && ch <= '9') return ch - '0';
  if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
  if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
  return -1;
}

class Parser {
 public:
  explicit Parser(std::string_view text) : text_(text) {}

  bool parse(RegexNode& out, std::string& error) {
    out = parse_alt();
    if (!failed_ && position_ != text_.size()) {
      fail("正规式在这里多出了字符 '" + std::string(1, text_[position_]) + "'");
    }
    if (failed_) {
      error = error_;
      return false;
    }
    return true;
  }

 private:
  bool at_end() const { return position_ >= text_.size(); }
  char peek() const { return text_[position_]; }

  void fail(const std::string& message) {
    if (failed_) return;
    failed_ = true;
    error_ = message + "（第 " + std::to_string(position_ + 1) + " 个字符）";
  }

  /// alt := term ('|' term)*
  RegexNode parse_alt() {
    RegexNode left = parse_term();
    while (!failed_ && !at_end() && peek() == '|') {
      ++position_;
      RegexNode right = parse_term();
      RegexNode node;
      node.kind = RegexNode::Kind::Alt;
      node.children.push_back(std::move(left));
      node.children.push_back(std::move(right));
      left = std::move(node);
    }
    return left;
  }

  /// term := factor*   （一个都没有 = 空串）
  RegexNode parse_term() {
    std::vector<RegexNode> parts;
    while (!failed_ && !at_end() && peek() != '|' && peek() != ')') {
      parts.push_back(parse_factor());
    }
    if (parts.empty()) return RegexNode{};
    if (parts.size() == 1) return std::move(parts.front());
    RegexNode node;
    node.kind = RegexNode::Kind::Concat;
    node.children = std::move(parts);
    return node;
  }

  /// factor := atom ('*' | '+' | '?')*
  RegexNode parse_factor() {
    RegexNode node = parse_atom();
    while (!failed_ && !at_end()) {
      RegexNode wrapped;
      if (peek() == '*') {
        wrapped.kind = RegexNode::Kind::Star;
      } else if (peek() == '+') {
        wrapped.kind = RegexNode::Kind::Plus;
      } else if (peek() == '?') {
        wrapped.kind = RegexNode::Kind::Optional;
      } else {
        break;
      }
      ++position_;
      wrapped.children.push_back(std::move(node));
      node = std::move(wrapped);
    }
    return node;
  }

  RegexNode parse_atom() {
    RegexNode node;
    if (at_end()) {
      fail("正规式意外结束");
      return node;
    }
    const char ch = peek();
    if (ch == '(') {
      ++position_;
      node = parse_alt();
      if (!failed_ && (at_end() || peek() != ')')) {
        fail("缺少右括号");
      } else if (!failed_) {
        ++position_;
      }
      return node;
    }
    if (ch == '[') return parse_set();
    if (ch == '.') {
      ++position_;
      node.kind = RegexNode::Kind::Any;
      return node;
    }
    if (ch == '\\') {
      ++position_;
      node.kind = RegexNode::Kind::Byte;
      node.byte = parse_escape();
      return node;
    }
    if (is_meta(ch)) {
      fail(std::string("元字符 '") + ch + "' 缺少左操作数");
      return node;
    }
    ++position_;
    node.kind = RegexNode::Kind::Byte;
    node.byte = static_cast<unsigned char>(ch);
    return node;
  }

  /// 读一个转义字符（反斜杠已消费）。
  unsigned char parse_escape() {
    if (at_end()) {
      fail("反斜杠后缺少字符");
      return 0;
    }
    const char ch = text_[position_++];
    switch (ch) {
      case 'n': return '\n';
      case 't': return '\t';
      case 'r': return '\r';
      case '0': return '\0';
      case 'x': {
        if (position_ + 2 > text_.size()) {
          fail("\\x 后需要两个十六进制数字");
          return 0;
        }
        const int high = hex_value(text_[position_]);
        const int low = hex_value(text_[position_ + 1]);
        if (high < 0 || low < 0) {
          fail("\\x 后需要两个十六进制数字");
          return 0;
        }
        position_ += 2;
        return static_cast<unsigned char>(high * 16 + low);
      }
      default: return static_cast<unsigned char>(ch);
    }
  }

  /// 字符集：[^a-z0-9]
  RegexNode parse_set() {
    RegexNode node;
    node.kind = RegexNode::Kind::Set;
    ++position_;  // '['
    bool negate = false;
    if (!at_end() && peek() == '^') {
      negate = true;
      ++position_;
    }
    bool any = false;
    while (!failed_ && !at_end() && peek() != ']') {
      const auto low = read_set_byte();
      if (failed_) break;
      if (!at_end() && peek() == '-' && position_ + 1 < text_.size() && text_[position_ + 1] != ']') {
        ++position_;  // '-'
        const auto high = read_set_byte();
        if (failed_ || high < low) {
          if (!failed_) fail("字符集区间的上界小于下界");
          break;
        }
        for (int value = low; value <= high; ++value) node.set[static_cast<std::size_t>(value)] = true;
      } else {
        node.set[low] = true;
      }
      any = true;
    }
    if (!failed_ && at_end()) fail("字符集缺少右方括号");
    if (!failed_) ++position_;  // ']'
    if (!any && !failed_) fail("字符集是空的");
    if (negate) {
      for (std::size_t i = 0; i < node.set.size(); ++i) node.set[i] = !node.set[i];
    }
    return node;
  }

  unsigned char read_set_byte() {
    if (at_end()) {
      fail("字符集意外结束");
      return 0;
    }
    const char ch = text_[position_];
    if (ch == '\\') {
      ++position_;
      return parse_escape();
    }
    ++position_;
    return static_cast<unsigned char>(ch);
  }

  std::string_view text_;
  std::size_t position_ = 0;
  bool failed_ = false;
  std::string error_;
};

}  // namespace

bool parse_regex(std::string_view text, RegexNode& out, std::string& error) {
  Parser parser(text);
  return parser.parse(out, error);
}

Frag compile_into(const RegexNode& node, Nfa& nfa) {
  switch (node.kind) {
    case RegexNode::Kind::Empty: {
      const int start = nfa.add_state();
      const int end = nfa.add_state();
      nfa.add_epsilon(start, end);
      return Frag{start, end};
    }
    case RegexNode::Kind::Byte: {
      const int start = nfa.add_state();
      const int end = nfa.add_state();
      nfa.add_edge(start, static_cast<int>(node.byte), end);
      return Frag{start, end};
    }
    case RegexNode::Kind::Any: {
      const int start = nfa.add_state();
      const int end = nfa.add_state();
      for (int byte = 0; byte < kAlphabetSize; ++byte) nfa.add_edge(start, byte, end);
      return Frag{start, end};
    }
    case RegexNode::Kind::Set: {
      const int start = nfa.add_state();
      const int end = nfa.add_state();
      for (int byte = 0; byte < kAlphabetSize; ++byte) {
        if (node.set[static_cast<std::size_t>(byte)]) nfa.add_edge(start, byte, end);
      }
      return Frag{start, end};
    }
    case RegexNode::Kind::Concat: {
      Frag result = compile_into(node.children.front(), nfa);
      for (std::size_t i = 1; i < node.children.size(); ++i) {
        const Frag next = compile_into(node.children[i], nfa);
        nfa.add_epsilon(result.end, next.start);
        result.end = next.end;
      }
      return result;
    }
    case RegexNode::Kind::Alt: {
      const int start = nfa.add_state();
      const int end = nfa.add_state();
      for (const RegexNode& child : node.children) {
        const Frag frag = compile_into(child, nfa);
        nfa.add_epsilon(start, frag.start);
        nfa.add_epsilon(frag.end, end);
      }
      return Frag{start, end};
    }
    case RegexNode::Kind::Star: {
      const Frag inner = compile_into(node.children.front(), nfa);
      const int start = nfa.add_state();
      const int end = nfa.add_state();
      nfa.add_epsilon(start, end);        // 0 次
      nfa.add_epsilon(start, inner.start);
      nfa.add_epsilon(inner.end, inner.start);  // 回到自己：多来几次
      nfa.add_epsilon(inner.end, end);
      return Frag{start, end};
    }
    case RegexNode::Kind::Plus: {
      const Frag inner = compile_into(node.children.front(), nfa);
      const int start = nfa.add_state();
      const int end = nfa.add_state();
      nfa.add_epsilon(start, inner.start);
      nfa.add_epsilon(inner.end, inner.start);
      nfa.add_epsilon(inner.end, end);
      return Frag{start, end};
    }
    case RegexNode::Kind::Optional: {
      const Frag inner = compile_into(node.children.front(), nfa);
      const int start = nfa.add_state();
      const int end = nfa.add_state();
      nfa.add_epsilon(start, end);
      nfa.add_epsilon(start, inner.start);
      nfa.add_epsilon(inner.end, end);
      return Frag{start, end};
    }
  }
  return Frag{};
}

Nfa compile_regex(const RegexNode& node) {
  Nfa nfa;
  const Frag frag = compile_into(node, nfa);
  nfa.start = frag.start;
  return nfa;
}

}  // namespace pl0::lex
