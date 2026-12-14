#pragma once

// src/lex/spec.hpp —— 严格模式 PL/0 记号的正规式表，以及两套 DFA。
//
// 【两套 DFA 是干什么用的】
//   generated_dfa()：由正规式表经 Thompson → 子集构造 → 最小化**算出来**的，
//                   交给 DfaLexer 当表驱动词法器用；
//   hand_dfa()     ：把 lexer.cpp 里手写的状态图（课件第 3 章 S10–S13）
//                   一字不差地**转录**成同一套数据结构。
//   两者语言相同 = 手写词法器与自动生成的词法器识别同一批单词，
//   这就是独创点⑪「DFA 等价性判定」要证明的命题。
//
// 【为什么两边都用 Word/Number 这种粗标签】
//   关键字（begin/end/…）与标识符在字符层是同一条正规式 [A-Za-z][A-Za-z0-9]*，
//   手写词法器也是「扫完整个单词再查关键字表」。所以 DFA 只判到「这是一个词」，
//   关键字判定留到扫描器的下一步 —— 两侧步骤一致，等价性才有意义。

#include <string>
#include <string_view>
#include <vector>

#include "automaton.hpp"
#include "regex.hpp"

namespace pl0::lex {

/// 一条记号的正规式。
struct TokenSpec {
  int label = 0;                 ///< 接受标记位下标
  std::string_view name;         ///< 记号名（报告用）
  std::string_view regex;        ///< 正规式（本仓库 regex.hpp 的写法）
};

/// 严格模式全部记号的正规式（与 lexer.cpp 的种别码一一对应）。
const std::vector<TokenSpec>& strict_spec();

/// 全部正规式的并：新建全局初态，用 ε 边连到每条正规式的入口。
Nfa strict_nfa();

/// 正规式 → NFA → 子集构造 → 最小 DFA。
Dfa generated_dfa();

/// 手写状态图转录成的 DFA。
Dfa hand_dfa();

/// 手写 DFA 的**故意改错**版本，用于演示等价性判定能抓到错、并给出最短反例。
/// 已支持：`lt-lookahead`（漏掉 '<' 看 '=' 的边）、`colon-assign`（孤立冒号当赋值符）。
Dfa hand_dfa_with_fault(std::string_view fault);

/// 位下标 → 记号名；Word/Number 之外翻译成种别码名。
std::string_view label_name_of(int label);

/// 报告用的正规式表（"记号 | 正规式 | 接受标记位"）。
std::string spec_table_text();

}  // namespace pl0::lex
