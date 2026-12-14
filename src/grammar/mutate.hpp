#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace pl0::grammar {

/// 单词级变异算子（issue #20 Q5）。四类：删除、替换、插入、交换相邻单词。
/// 一次变异只改**一处**单词，因此「改了什么」永远能说清，失败时也能最小化复现。
enum class MutationKind { Delete, Replace, Insert, Swap };

std::string_view mutation_name(MutationKind kind);

/// 一个单词在源码里的字节区间（半开）。切分规则与严格模式词法器一致：
/// 标识符 = 字母(字母|数字)*、整数 = 数字+、双字符运算符 `:= <= >= <>`、其余单字符；
/// 空白（含换行、制表）跳过。严格模式没有注释，所以这里也不处理注释。
struct WordSpan {
  std::size_t begin = 0;
  std::size_t end = 0;
};

std::vector<WordSpan> split_words(std::string_view text);

struct Mutant {
  std::string text;
  MutationKind kind = MutationKind::Delete;
  std::size_t index = 0;  ///< 被改动的单词下标（插入时为插入点）
  std::string detail;     ///< 人读的一句话，失败定位用
};

/// 按给定种子随机选一处、随机选一个算子。
Mutant mutate_once(std::string_view text, std::uint32_t seed);

/// 指定算子的一处变异（测试与定向使用）。
Mutant mutate_once(std::string_view text, std::uint32_t seed, MutationKind kind);

/// 按 seed, seed+1, … 生成 count 个互不相同的变体；文本里没有单词时返回空。
std::vector<Mutant> mutate_many(std::string_view text, std::uint32_t seed, int count);

}  // namespace pl0::grammar
