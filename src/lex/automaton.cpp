// src/lex/automaton.cpp —— NFA/DFA 的四个算法：子集构造、最小化、等价性判定。

#include "automaton.hpp"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <map>
#include <utility>

namespace pl0::lex {
namespace {

/// 单比特位集 → 位下标；0 或多比特返回 -1。
int single_bit(std::uint64_t mask) {
  if (mask == 0) return -1;
  int index = 0;
  while ((mask & 1U) == 0U) {
    mask >>= 1U;
    ++index;
  }
  return (mask >> 1U) == 0U ? index : -1;
}

/// 把状态集合编码成可比较的键（每个下标 4 字节）。
std::string encode(const std::vector<int>& states) {
  std::string key;
  key.reserve(states.size() * 4);
  for (const int value : states) {
    const auto raw = static_cast<std::uint32_t>(value);
    key.push_back(static_cast<char>(raw & 0xFFU));
    key.push_back(static_cast<char>((raw >> 8U) & 0xFFU));
    key.push_back(static_cast<char>((raw >> 16U) & 0xFFU));
    key.push_back(static_cast<char>((raw >> 24U) & 0xFFU));
  }
  return key;
}

void sort_unique(std::vector<int>& values) {
  std::sort(values.begin(), values.end());
  values.erase(std::unique(values.begin(), values.end()), values.end());
}

}  // namespace

AcceptMask label_bit(int label) {
  return label < 0 || label >= 64 ? 0U : (std::uint64_t{1} << label);
}

int bit_index(AcceptMask mask) { return single_bit(mask); }

int first_label(AcceptMask mask) {
  if (mask == 0) return -1;
  int index = 0;
  while ((mask & 1U) == 0U) {
    mask >>= 1U;
    ++index;
  }
  return index;
}

// ---------------------------------------------------------------------------
// NFA
// ---------------------------------------------------------------------------

int Nfa::add_state(AcceptMask mask) {
  go.emplace_back();
  go.back().fill(-1);
  accept.push_back(mask);
  epsilon.emplace_back();
  return size() - 1;
}

void Nfa::add_edge(int from, int byte, int to) {
  go[static_cast<std::size_t>(from)][static_cast<std::size_t>(byte)] = to;
}

void Nfa::add_epsilon(int from, int to) {
  epsilon[static_cast<std::size_t>(from)].push_back(to);
}

std::vector<int> Nfa::closure(const std::vector<int>& states) const {
  std::vector<int> result;
  std::vector<char> seen(go.size(), 0);
  std::vector<int> stack;
  for (const int state : states) {
    if (state >= 0 && state < size() && seen[static_cast<std::size_t>(state)] == 0) {
      seen[static_cast<std::size_t>(state)] = 1;
      stack.push_back(state);
    }
  }
  while (!stack.empty()) {
    const int state = stack.back();
    stack.pop_back();
    result.push_back(state);
    for (const int next : epsilon[static_cast<std::size_t>(state)]) {
      if (seen[static_cast<std::size_t>(next)] == 0) {
        seen[static_cast<std::size_t>(next)] = 1;
        stack.push_back(next);
      }
    }
  }
  sort_unique(result);
  return result;
}

// ---------------------------------------------------------------------------
// DFA
// ---------------------------------------------------------------------------

int Dfa::run(std::string_view text) const {
  int state = start;
  for (const char ch : text) {
    state = step(state, static_cast<unsigned char>(ch));
  }
  return state;
}

bool Dfa::accepts(std::string_view text) const {
  const int state = run(text);
  return state >= 0 && !is_sink(state) && accept_of(state) != 0;
}

int Dfa::live_states() const {
  int count = 0;
  for (int state = 0; state < size(); ++state) {
    if (!is_sink(state)) ++count;
  }
  return count;
}

std::vector<std::vector<Dfa::RangeEdge>> Dfa::range_edges() const {
  std::vector<std::vector<RangeEdge>> result(go.size());
  for (std::size_t state = 0; state < go.size(); ++state) {
    int begin = -1;
    int target = -1;
    auto flush = [&](int end) {
      if (begin < 0) return;
      const int to = target;
      const bool dead = to < 0 || to == sink;
      if (!dead) {
        result[state].push_back(RangeEdge{static_cast<unsigned char>(begin),
                                          static_cast<unsigned char>(end), to});
      }
      begin = -1;
    };
    for (int byte = 0; byte < kAlphabetSize; ++byte) {
      const int to = go[state][static_cast<std::size_t>(byte)];
      if (begin >= 0 && to == target) continue;
      flush(byte - 1);
      begin = byte;
      target = to;
    }
    flush(kAlphabetSize - 1);
  }
  return result;
}

std::string Dfa::to_string(std::string_view (*label_name)(int)) const {
  std::string text;
  text += name.empty() ? std::string("DFA") : name;
  text += "：状态 " + std::to_string(live_states()) + " 个";
  if (sink >= 0) text += "（另有死状态 1 个，已省略）";
  text += "\n";
  const auto edges = range_edges();
  for (int state = 0; state < size(); ++state) {
    if (is_sink(state)) continue;
    text += "  s" + std::to_string(state);
    if (state == start) text += "（初态）";
    const AcceptMask mask = accept_of(state);
    if (mask != 0) {
      text += "  终态[";
      bool first = true;
      for (int label = 0; label < 64; ++label) {
        if ((mask & label_bit(label)) == 0) continue;
        if (!first) text += ',';
        first = false;
        text += label_name != nullptr ? std::string(label_name(label)) : std::to_string(label);
      }
      text += "]";
    }
    text += "\n";
    for (const RangeEdge& edge : edges[static_cast<std::size_t>(state)]) {
      text += "    ";
      const auto show = [](unsigned char lo, unsigned char hi) {
        std::string part;
        if (lo == hi) {
          if (lo >= 0x20 && lo < 0x7F) {
            part += '\'';
            part += static_cast<char>(lo);
            part += '\'';
          } else {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "0x%02X", lo);
            part += buffer;
          }
        } else {
          part += '[';
          part += (lo >= 0x20 && lo < 0x7F) ? static_cast<char>(lo) : '?';
          part += '-';
          part += (hi >= 0x20 && hi < 0x7F) ? static_cast<char>(hi) : '?';
          part += ']';
        }
        return part;
      };
      text += show(edge.lo, edge.hi);
      text += " → s" + std::to_string(edge.to) + "\n";
    }
  }
  return text;
}

// ---------------------------------------------------------------------------
// 子集构造（教材 S20–S24）
// ---------------------------------------------------------------------------

Dfa subset_construct(const Nfa& nfa, std::string name) {
  Dfa out;
  out.name = std::move(name);
  out.start = 0;

  std::vector<std::vector<int>> sets;          // DFA 状态 → NFA 状态集合
  std::map<std::string, int> known;            // 集合 → DFA 状态号

  auto intern = [&](std::vector<int> states) -> int {
    sort_unique(states);
    const std::string key = encode(states);
    if (const auto it = known.find(key); it != known.end()) return it->second;
    const int id = static_cast<int>(sets.size());
    known.emplace(key, id);
    sets.push_back(std::move(states));
    out.go.emplace_back();
    out.go.back().fill(-1);
    AcceptMask mask = 0;
    for (const int state : sets.back()) {
      mask |= nfa.accept[static_cast<std::size_t>(state)];
    }
    out.accept.push_back(mask);
    return id;
  };

  out.start = intern(nfa.closure({nfa.start}));

  for (std::size_t index = 0; index < sets.size(); ++index) {
    for (int byte = 0; byte < kAlphabetSize; ++byte) {
      std::vector<int> moved;
      for (const int state : sets[index]) {
        const int next = nfa.go[static_cast<std::size_t>(state)][static_cast<std::size_t>(byte)];
        if (next >= 0) moved.push_back(next);
      }
      if (moved.empty()) {
        // 空集 = 死状态：整个 DFA 只有这一个。
        if (out.sink < 0) out.sink = intern({});
        out.go[index][static_cast<std::size_t>(byte)] = out.sink;
      } else {
        out.go[index][static_cast<std::size_t>(byte)] = intern(nfa.closure(moved));
      }
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
// 最小化（教材 S25–S27 的划分法）
// ---------------------------------------------------------------------------

Dfa minimize(const Dfa& dfa, std::string name) {
  const int count = dfa.size();
  if (count == 0) return dfa;

  // 1. 初始划分：接受标记相同者同类。
  std::map<AcceptMask, int> initial;
  std::vector<int> classes(static_cast<std::size_t>(count), 0);
  for (int state = 0; state < count; ++state) {
    const AcceptMask mask = dfa.accept_of(state);
    const auto it = initial.find(mask);
    if (it == initial.end()) {
      const int id = static_cast<int>(initial.size());
      initial.emplace(mask, id);
      classes[static_cast<std::size_t>(state)] = id;
    } else {
      classes[static_cast<std::size_t>(state)] = it->second;
    }
  }

  // 2. 反复细分：同类的两个状态，若某字节的去向不同类，就分到不同类。
  for (;;) {
    std::map<std::string, int> refined;
    std::vector<int> next_classes(static_cast<std::size_t>(count), 0);
    for (int state = 0; state < count; ++state) {
      std::string key;
      key.reserve(8 + kAlphabetSize * 4);
      const AcceptMask mask = dfa.accept_of(state);
      for (int byte = 0; byte < 8; ++byte) {
        key.push_back(static_cast<char>((mask >> (byte * 8)) & 0xFFU));
      }
      for (int byte = 0; byte < kAlphabetSize; ++byte) {
        const int target = dfa.go[static_cast<std::size_t>(state)][static_cast<std::size_t>(byte)];
        const auto target_class = static_cast<std::uint32_t>(classes[static_cast<std::size_t>(target)]);
        for (int shift = 0; shift < 4; ++shift) {
          key.push_back(static_cast<char>((target_class >> (shift * 8)) & 0xFFU));
        }
      }
      const auto it = refined.find(key);
      if (it == refined.end()) {
        const int id = static_cast<int>(refined.size());
        refined.emplace(key, id);
        next_classes[static_cast<std::size_t>(state)] = id;
      } else {
        next_classes[static_cast<std::size_t>(state)] = it->second;
      }
    }
    const bool stable = next_classes == classes;
    classes = std::move(next_classes);
    if (stable) break;
  }

  // 3. 用类号重建 DFA，每类取一个代表。
  const int class_count = *std::max_element(classes.begin(), classes.end()) + 1;
  std::vector<int> representative(static_cast<std::size_t>(class_count), -1);
  for (int state = 0; state < count; ++state) {
    auto& slot = representative[static_cast<std::size_t>(classes[static_cast<std::size_t>(state)])];
    if (slot < 0) slot = state;
  }

  Dfa out;
  out.name = std::move(name);
  out.go.resize(static_cast<std::size_t>(class_count));
  out.accept.assign(static_cast<std::size_t>(class_count), 0);
  for (int cls = 0; cls < class_count; ++cls) {
    const int source = representative[static_cast<std::size_t>(cls)];
    out.accept[static_cast<std::size_t>(cls)] = dfa.accept_of(source);
    for (int byte = 0; byte < kAlphabetSize; ++byte) {
      const int target = dfa.go[static_cast<std::size_t>(source)][static_cast<std::size_t>(byte)];
      out.go[static_cast<std::size_t>(cls)][static_cast<std::size_t>(byte)] =
          classes[static_cast<std::size_t>(target)];
    }
  }
  out.start = classes[static_cast<std::size_t>(dfa.start)];
  out.sink = dfa.sink >= 0 ? classes[static_cast<std::size_t>(dfa.sink)] : -1;
  return out;
}

// ---------------------------------------------------------------------------
// 等价性判定（独创点⑪）：乘积自动机 + BFS 找最短反例
// ---------------------------------------------------------------------------

bool equivalent(const Dfa& a, const Dfa& b, std::string* witness) {
  if (a.size() == 0 || b.size() == 0) return false;
  if (witness != nullptr) witness->clear();

  const auto width = static_cast<std::uint64_t>(b.size());
  const auto key_of = [width](int left, int right) {
    return static_cast<std::uint64_t>(left) * width + static_cast<std::uint64_t>(right);
  };

  struct Step {
    std::uint64_t previous = 0;
    int byte = -1;  ///< -1 表示起点
  };
  std::map<std::uint64_t, Step> parent;
  std::deque<std::uint64_t> queue;

  const std::uint64_t start_key = key_of(a.start, b.start);
  parent.emplace(start_key, Step{start_key, -1});
  queue.push_back(start_key);

  while (!queue.empty()) {
    const std::uint64_t current = queue.front();
    queue.pop_front();
    const int left = static_cast<int>(current / width);
    const int right = static_cast<int>(current % width);

    // 终态标记不同 = 找到区分串（BFS 保证最短）。
    if (a.accept_of(left) != b.accept_of(right)) {
      if (witness != nullptr) {
        std::string reversed;
        std::uint64_t cursor = current;
        while (parent[cursor].byte >= 0) {
          reversed.push_back(static_cast<char>(parent[cursor].byte));
          cursor = parent[cursor].previous;
        }
        *witness = std::string(reversed.rbegin(), reversed.rend());
      }
      return false;
    }

    for (int byte = 0; byte < kAlphabetSize; ++byte) {
      const int next_left = a.step(left, static_cast<unsigned char>(byte));
      const int next_right = b.step(right, static_cast<unsigned char>(byte));
      const std::uint64_t next_key = key_of(next_left, next_right);
      if (parent.find(next_key) != parent.end()) continue;
      parent.emplace(next_key, Step{current, byte});
      queue.push_back(next_key);
    }
  }
  return true;
}

std::string escape(const std::string& text) {
  std::string out;
  out.reserve(text.size() + 2);
  for (const char ch : text) {
    const auto byte = static_cast<unsigned char>(ch);
    if (byte >= 0x20 && byte < 0x7F && byte != '"' && byte != '\\') {
      out.push_back(ch);
    } else if (byte == '"' || byte == '\\') {
      out.push_back('\\');
      out.push_back(ch);
    } else {
      char buffer[8];
      std::snprintf(buffer, sizeof(buffer), "\\x%02X", byte);
      out += buffer;
    }
  }
  return out;
}

}  // namespace pl0::lex
