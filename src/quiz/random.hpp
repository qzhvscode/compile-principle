#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace pl0::quiz {

class SplitMix64 {
 public:
  explicit constexpr SplitMix64(std::uint64_t seed) noexcept : state_(seed) {}

  constexpr std::uint64_t next() noexcept {
    auto x = (state_ += 0x9e3779b97f4a7c15ULL);
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
  }

  constexpr std::uint64_t next_bounded(std::uint64_t bound) {
    if (bound == 0) throw std::invalid_argument("随机上界必须大于零");
    const auto threshold = (std::uint64_t{0} - bound) % bound;
    for (;;) {
      const auto value = next();
      if (value >= threshold) return value % bound;
    }
  }

 private:
  std::uint64_t state_;
};

template <typename Range>
void fisher_yates_shuffle(Range& values, SplitMix64& random) {
  for (auto size = values.size(); size > 1; --size) {
    const auto index = static_cast<decltype(size)>(random.next_bounded(size));
    using std::swap;
    swap(values[size - 1], values[index]);
  }
}

inline std::string fnv1a_64(std::string_view value) {
  std::uint64_t hash = 14695981039346656037ULL;
  for (char byte : value) {
    hash ^= static_cast<unsigned char>(byte);
    hash *= 1099511628211ULL;
  }
  constexpr std::string_view hex = "0123456789abcdef";
  std::string text(16, '0');
  for (auto i = text.size(); i > 0; --i) {
    text[i - 1] = hex[hash & 0xf];
    hash >>= 4;
  }
  return text;
}

}  // namespace pl0::quiz
