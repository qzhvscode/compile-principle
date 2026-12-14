#include "name_table.hpp"

#include <limits>
#include <stdexcept>

namespace pl0 {

// 课件第 3 章 S10–S13 的标识符识别后填表。输入完整名字，输出驻留编号。
// 哈希索引复用已有编号，首次出现时在稳定的名字序列尾部存一份原文。
NameId NameTable::intern(std::string_view name) {
  if (const auto it = ids_.find(name); it != ids_.end()) {
    return it->second;
  }
  if (names_.size() >= std::numeric_limits<NameId>::max()) {
    throw std::length_error("名字表已超出编号容量");
  }

  const auto id = static_cast<NameId>(names_.size());
  names_.emplace_back(name);
  try {
    ids_.emplace(names_.back(), id);
  } catch (...) {
    names_.pop_back();
    throw;
  }
  return id;
}

// 课件第 3 章 S10–S13 的标识符属性。输入名字编号，输出原文视图。
// 直接用编号索引名字序列，超出已有编号时返回空值。
std::optional<std::string_view> NameTable::lookup(NameId id) const noexcept {
  if (id >= names_.size()) {
    return std::nullopt;
  }
  return std::string_view{names_[id]};
}

}  // namespace pl0
