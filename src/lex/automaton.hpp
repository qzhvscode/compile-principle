#pragma once

// src/lex/automaton.hpp —— NFA / DFA 的数据结构与四个算法。
//
// 【为什么自己写一套】
//   分工 §3-A 要求「正规式 → NFA → DFA → 最小 DFA 自动生成表驱动词法器」，
//   并且要有独创点⑪「DFA 等价性判定」。两件事都只需要最基础的集合运算，
//   引入第三方自动机库反而看不清算法本体，所以这里按教材第 3 章重写一遍：
//
//     正规式 ──Thompson（S15–S19）──▶ NFA
//            ──子集构造（S20–S24）──▶ DFA
//            ──Hopcroft/Moore 划分（S25–S27）──▶ 最小 DFA
//            ──乘积自动机 + BFS ──▶ 等价？不等给最短反例
//
// 【字母表口径】
//   源码按 UTF-8 **字节**扫描（与手写词法器一致），所以字母表固定为 0..255。
//   多字节字符在词法层天然是不可识别字节，报 E1001，与手写实现同一条错误。
//
// 【为什么 DFA 一定要有死状态】
//   最小化与等价性判定都在「全函数」上做：每个状态对每个字节都有转移。
//   缺边一律补到唯一的死状态（sink，非终态、各字节自环），这样划分算法不必
//   单独讨论「没有转移」这种特例，乘积自动机的状态对也总是可推进的。

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace pl0::lex {

/// 字母表大小：0..255 全部字节。
constexpr int kAlphabetSize = 256;

/// 接受标记位集：一位对应一个「接受记号类」。
/// 一个状态可以同时是多个类的终态（例如标识符终态也是全部关键字的入口），
/// 具体落到哪个种别码由扫描器按最长匹配 + 优先级决定。
using AcceptMask = std::uint64_t;

/// 字符层的两个类，与种别码分开编号：关键字/名字表判定发生在 DFA 之后，
/// 与手写词法器的步骤完全一致。其余类的位序 = kLabelKindBase + 种别码。
constexpr int kLabelWord = 0;    ///< [A-Za-z][A-Za-z0-9]*（关键字或标识符）
constexpr int kLabelNumber = 1;  ///< [0-9]+
constexpr int kLabelKindBase = 2;

/// 位集里第 label 位。
AcceptMask label_bit(int label);

/// 单比特位集 → 下标；0 或多比特 → -1。用于把终态翻译回记号类。
int bit_index(AcceptMask mask);

/// 位集里最小的那个类（多终态时按编号优先级取，编号小的优先）。
int first_label(AcceptMask mask);

// ---------------------------------------------------------------------------
// NFA
// ---------------------------------------------------------------------------

/// 不确定有限自动机（Thompson 构造的产物）。ε 边单独存，避免和字节 0 混淆。
struct Nfa {
  int start = 0;
  std::vector<AcceptMask> accept;                    ///< 每状态的接受标记
  std::vector<std::array<int, kAlphabetSize>> go;    ///< 读一个字节的去向（-1 无边）
  std::vector<std::vector<int>> epsilon;             ///< ε 边

  /// 新增一个状态，返回下标。
  int add_state(AcceptMask mask = 0);
  void add_edge(int from, int byte, int to);
  void add_epsilon(int from, int to);
  int size() const { return static_cast<int>(go.size()); }

  /// 状态集合的 ε-闭包（结果按升序去重）。
  std::vector<int> closure(const std::vector<int>& states) const;
};

// ---------------------------------------------------------------------------
// DFA
// ---------------------------------------------------------------------------

/// 确定的有限自动机，转移函数**全定义**（缺边补死状态）。
struct Dfa {
  std::string name;
  int start = 0;
  int sink = -1;  ///< 死状态：非终态、各字节自环
  std::vector<std::array<int, kAlphabetSize>> go;
  std::vector<AcceptMask> accept;

  int size() const { return static_cast<int>(go.size()); }
  int step(int state, unsigned char byte) const { return go[static_cast<std::size_t>(state)][byte]; }
  /// 从初态走完 text，返回终态下标；落到死状态就是拒绝。
  int run(std::string_view text) const;
  bool accepts(std::string_view text) const;
  bool is_sink(int state) const { return state == sink; }
  /// 终态接受的标记。
  AcceptMask accept_of(int state) const { return accept[static_cast<std::size_t>(state)]; }
  /// 非死状态的个数（报告里报「最小 DFA 状态数」用这个，不把死状态算进去）。
  int live_states() const;

  /// 把同一去向的连续字节压成区间，报告画表用。
  struct RangeEdge {
    unsigned char lo = 0;
    unsigned char hi = 0;
    int to = -1;
  };
  std::vector<std::vector<RangeEdge>> range_edges() const;

  /// 报告/命令行打印用：状态、终态标记、区间化的转移。
  /// label_name 把位下标翻译成记号名字；传 nullptr 就打编号。
  std::string to_string(std::string_view (*label_name)(int)) const;
};

/// 子集构造（教材 S20–S24）。空集合并成唯一死状态。
Dfa subset_construct(const Nfa& nfa, std::string name = {});

/// 最小化（教材 S25–S27 的划分法）。输入必须是全函数 DFA。
Dfa minimize(const Dfa& dfa, std::string name = {});

/// 乘积自动机 + BFS：两个 DFA 识别同一语言则返回 true。
/// 不同时把**最短**反例串写进 witness（不可打印字节转义成 \xHH）。
bool equivalent(const Dfa& a, const Dfa& b, std::string* witness = nullptr);

/// 把字符串转义成可打印形式（用于打印反例串）。
std::string escape(const std::string& text);

}  // namespace pl0::lex
