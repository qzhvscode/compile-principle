#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "pl0/prov.hpp"
#include "pl0/source.hpp"

namespace pl0::explain {

struct ProvRecord {
  ProvId id = kNoProv;
  Stage stage = Stage::Source;
  std::optional<SourceRange> range;
  std::vector<ProvId> parents;
};

/// 契约 §7：一次编译使用一张表，父节点先登记，编号按 1 起分配。
class ProvRegistry {
 public:
  ProvRegistry() = default;
  ProvRegistry(const ProvRegistry&) = delete;
  ProvRegistry& operator=(const ProvRegistry&) = delete;
  ProvRegistry(ProvRegistry&&) noexcept = default;
  ProvRegistry& operator=(ProvRegistry&&) noexcept = default;

  ProvId add(Stage stage, std::optional<SourceRange> range, std::span<const ProvId> parents = {});
  bool contains(ProvId id) const noexcept;
  const ProvRecord& at(ProvId id) const;
  std::span<const ProvRecord> records() const noexcept { return records_; }
  std::size_t size() const noexcept { return records_.size(); }

  std::vector<ProvId> ancestors(ProvId id) const;
  std::optional<SourceRange> source_of(ProvId id) const;
  std::map<ProvId, SourceRange> source_map() const;

 private:
  std::vector<ProvRecord> records_;
};

std::string_view stage_name(Stage stage);
std::string prov_json(const ProvRegistry& registry);

}  // namespace pl0::explain
