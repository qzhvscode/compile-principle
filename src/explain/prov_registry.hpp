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

  /// 登记一条新的溯源记录并返回从 1 起的连续编号。
  /// 注意：调用 add() 可能触发内部存储重分配，先前取得的 at() 引用与 records() 视图可能失效。
  ProvId add(Stage stage, std::optional<SourceRange> range, std::span<const ProvId> parents = {});
  bool contains(ProvId id) const noexcept;
  /// 按编号查询记录；后续调用 add() 后该引用可能失效。
  const ProvRecord& at(ProvId id) const;
  /// 返回全部记录的只读视图；后续调用 add() 后该视图可能失效。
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
