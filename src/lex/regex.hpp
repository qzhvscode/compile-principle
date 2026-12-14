#pragma once

// src/lex/regex.hpp —— 正规式：解析 + Thompson 构造（教材第 3 章 S15–S19）。
//
// 支持的写法（够描述 PL/0 的全部记号，多余的花样不加）：
//     ab        连接
//     a|b       选择
//     a*  a+  a?  闭包、正闭包、可选
//     (ab)      分组
//     [a-z0-9]  字符集（支持区间与 ^ 取反）
//     .         任意一个字节
//     \xHH      按十六进制写一个字节；\+ \( 等转义；\n \t \r
//
// Thompson 构造保持「状态数 = O(正规式长度)」，每个状态最多两条 ε 出边，
// 因此子集构造（automaton.cpp）的输入规模可控。

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "automaton.hpp"

namespace pl0::lex {

/// 正规式语法树。
struct RegexNode {
  enum class Kind : std::uint8_t { Empty, Byte, Any, Set, Concat, Alt, Star, Plus, Optional };

  Kind kind = Kind::Empty;
  unsigned char byte = 0;
  std::array<bool, kAlphabetSize> set{};  ///< Kind::Set 时的字节集合
  std::vector<RegexNode> children;
};

/// 解析正规式。失败时 error 写中文原因（带出错位置），out 不保证可用。
bool parse_regex(std::string_view text, RegexNode& out, std::string& error);

/// 一个 Thompson 片段：入口状态与出口状态。
struct Frag {
  int start = 0;
  int end = 0;
};

/// 把一个正规式片段并进已有 NFA，返回片段出入口。
/// 调用方负责给 exit 状态打接受标记，并把各片段的 start 用 ε 边连到全局初态。
Frag compile_into(const RegexNode& node, Nfa& nfa);

/// 单条正规式 → 独立 NFA（终态不带标记，测试用）。
Nfa compile_regex(const RegexNode& node);

}  // namespace pl0::lex
