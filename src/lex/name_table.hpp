#pragma once

#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

#include "pl0/token.hpp"

namespace pl0 {

/// 一次编译的名字表，编号按首次出现顺序从 0 分配。
class NameTable {
 public:
  NameTable() = default;
  NameTable(const NameTable&) = delete;
  NameTable& operator=(const NameTable&) = delete;

  NameId intern(std::string_view name);

  /// 未知编号返回 nullopt，已知名字的视图与名字表同寿命。
  std::optional<std::string_view> lookup(NameId id) const noexcept;

 private:
  // 尾部插入不移动已有名字，哈希索引和 lookup 的视图指向同一份字符串。
  std::deque<std::string> names_;
  std::unordered_map<std::string_view, NameId> ids_;
};

}  // namespace pl0
