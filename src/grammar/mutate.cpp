// 单词级变异器（issue #20 Q5）。
//
// 用途是给前端做「有界噪声」：每次都只动一处单词，既能造出语法/语义错误，也能造出
// 仍然合法的程序。变异本身是纯函数（输入文本 + 种子 → 输出文本），不持有状态，
// 因此可以按种子复现任意一个变体，也方便 C 拿去做差分测试。

#include "mutate.hpp"

#include <algorithm>
#include <array>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pl0::grammar {
namespace {

bool is_space(char ch) noexcept {
  return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\f' || ch == '\v';
}

bool is_letter(char ch) noexcept {
  return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

bool is_digit(char ch) noexcept { return ch >= '0' && ch <= '9'; }

/// 插入/替换用的单词池：关键字、运算符、字面量与一个未声明的名字。
/// 未声明的名字是故意的——它能稳定地造出 S01 这类语义错误。
constexpr std::array<std::string_view, 34> kVocabulary{
    "program", "const",      "var",  "procedure", "begin", "end",  "if",   "then", "else",
    "while",   "do",         "call", "read",      "write", "odd",  ":=",   ";",    ",",
    "(",       ")",          "=",    "<>",        "<",     "<=",   ">",    ">=",   "+",
    "-",       "*",          "/",    "0",         "7",     "42",   "zz",
};

std::size_t random_index(std::mt19937& rng, std::size_t bound) {
  std::uniform_int_distribution<std::size_t> dist(0, bound - 1);
  return dist(rng);
}

/// 拼一份替换后的文本：把 [begin, end) 换成 replacement。
std::string splice(std::string_view text, std::size_t begin, std::size_t end,
                   std::string_view replacement) {
  std::string out;
  out.reserve(text.size() - (end - begin) + replacement.size());
  out.append(text.substr(0, begin));
  out.append(replacement);
  out.append(text.substr(end));
  return out;
}

}  // namespace

std::string_view mutation_name(MutationKind kind) {
  switch (kind) {
    case MutationKind::Delete: return "删除";
    case MutationKind::Replace: return "替换";
    case MutationKind::Insert: return "插入";
    case MutationKind::Swap: return "交换相邻";
  }
  return "?";
}

std::vector<WordSpan> split_words(std::string_view text) {
  std::vector<WordSpan> words;
  std::size_t i = 0;
  while (i < text.size()) {
    const char ch = text[i];
    if (is_space(ch)) {
      ++i;
      continue;
    }
    if (is_letter(ch)) {
      const std::size_t begin = i;
      while (i < text.size() && (is_letter(text[i]) || is_digit(text[i]))) ++i;
      words.push_back({begin, i});
      continue;
    }
    if (is_digit(ch)) {
      const std::size_t begin = i;
      while (i < text.size() && is_digit(text[i])) ++i;
      words.push_back({begin, i});
      continue;
    }
    if (i + 1 < text.size()) {
      const std::string_view two = text.substr(i, 2);
      if (two == ":=" || two == "<=" || two == ">=" || two == "<>") {
        words.push_back({i, i + 2});
        i += 2;
        continue;
      }
    }
    words.push_back({i, i + 1});
    ++i;
  }
  return words;
}

Mutant mutate_once(std::string_view text, std::uint32_t seed) {
  std::mt19937 rng(seed);
  std::uniform_int_distribution<int> kind_dist(0, 3);
  const auto kind = static_cast<MutationKind>(kind_dist(rng));
  return mutate_once(text, seed, kind);
}

Mutant mutate_once(std::string_view text, std::uint32_t seed, MutationKind kind) {
  const std::vector<WordSpan> words = split_words(text);
  std::mt19937 rng(seed ^ 0x9E3779B9U);

  Mutant result;
  result.kind = kind;
  result.text = std::string{text};

  if (words.empty()) {
    result.detail = "没有单词，未改动";
    return result;
  }

  switch (kind) {
    case MutationKind::Delete: {
      const std::size_t i = random_index(rng, words.size());
      // 连同相邻空白一起删，避免留下孤立的双空格干扰阅读；
      // 删最后一个单词时向前吞掉分隔空白，所以区间起点是「前一个单词的终点」。
      const std::size_t begin = i + 1 < words.size() ? words[i].begin : (i > 0 ? words[i - 1].end : 0);
      const std::size_t end = i + 1 < words.size() ? words[i + 1].begin : words[i].end;
      result.text = splice(text, begin, end, "");
      result.index = i;
      result.detail = "删除第 " + std::to_string(i) + " 个单词";
      break;
    }
    case MutationKind::Replace: {
      const std::size_t i = random_index(rng, words.size());
      const std::string_view current = text.substr(words[i].begin, words[i].end - words[i].begin);
      std::string_view replacement = kVocabulary[random_index(rng, kVocabulary.size())];
      for (int attempt = 0; attempt < 4 && replacement == current; ++attempt) {
        replacement = kVocabulary[random_index(rng, kVocabulary.size())];
      }
      if (replacement == current) replacement = replacement == "zz" ? "0" : "zz";
      result.text = splice(text, words[i].begin, words[i].end, replacement);
      result.index = i;
      result.detail = "把第 " + std::to_string(i) + " 个单词 " + std::string{current} + " 换成 " +
                      std::string{replacement};
      break;
    }
    case MutationKind::Insert: {
      const std::size_t at = random_index(rng, words.size() + 1);  // == size 表示追加到末尾
      const std::string_view word = kVocabulary[random_index(rng, kVocabulary.size())];
      // 前后都补空格：否则 `1` 前面插 `0` 会粘成 `10`、`zz` 后面粘上标识符会合成一个单词，
      // 变异的「只改一处、只多一个单词」就不成立了。
      if (at == words.size()) {
        result.text = std::string{text};
        if (!result.text.empty() && !is_space(result.text.back())) result.text.push_back(' ');
        result.text.append(word);
      } else {
        result.text = splice(text, words[at].begin, words[at].begin, " " + std::string{word});
      }
      result.index = at;
      result.detail = "在第 " + std::to_string(at) + " 个单词之前插入 " + std::string{word};
      break;
    }
    case MutationKind::Swap: {
      if (words.size() < 2) {
        // 少于两个单词时交换没有意义，退化成插入，保证变体一定与原文本不同。
        return mutate_once(text, seed, MutationKind::Insert);
      }
      const std::size_t i = random_index(rng, words.size() - 1);
      const std::string_view first = text.substr(words[i].begin, words[i].end - words[i].begin);
      const std::string_view second =
          text.substr(words[i + 1].begin, words[i + 1].end - words[i + 1].begin);
      const std::string_view gap = text.substr(words[i].end, words[i + 1].begin - words[i].end);
      std::string swapped{second};
      swapped.append(gap.empty() ? " " : std::string{gap});
      swapped.append(first);
      result.text = splice(text, words[i].begin, words[i + 1].end, swapped);
      result.index = i;
      result.detail = "交换第 " + std::to_string(i) + " 与 " + std::to_string(i + 1) + " 个单词";
      break;
    }
  }
  return result;
}

std::vector<Mutant> mutate_many(std::string_view text, std::uint32_t seed, int count) {
  std::vector<Mutant> out;
  if (count <= 0) return out;
  out.reserve(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    Mutant mutant = mutate_once(text, seed + static_cast<std::uint32_t>(i));
    // 没改动（空输入、或交换两个完全相同的相邻单词）不算变体。
    if (text == mutant.text) continue;
    const bool duplicate = std::any_of(out.begin(), out.end(),
                                       [&](const Mutant& other) { return other.text == mutant.text; });
    if (!duplicate) out.push_back(std::move(mutant));
  }
  return out;
}

}  // namespace pl0::grammar
