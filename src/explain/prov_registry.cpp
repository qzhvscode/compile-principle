#include "prov_registry.hpp"

#include <algorithm>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace pl0::explain {

// 契约 §7：先核对阶段、编号容量及父节点，只在记录准备好后入表。
// 归档的直接父节点按首次出现顺序去重，编号取当前表长加一。
ProvId ProvRegistry::add(Stage stage, std::optional<SourceRange> range,
                         std::span<const ProvId> parents) {
  stage_name(stage);
  if (records_.size() >= std::numeric_limits<ProvId>::max()) {
    throw std::logic_error("溯源编号已耗尽");
  }
  std::vector<ProvId> unique;
  unique.reserve(parents.size());
  std::unordered_set<ProvId> seen;
  for (auto parent : parents) {
    if (parent == kNoProv) throw std::logic_error("溯源父节点不能为 0");
    if (!contains(parent)) throw std::logic_error("溯源父节点尚未登记");
    if (seen.insert(parent).second) unique.push_back(parent);
  }
  const auto id = static_cast<ProvId>(records_.size() + 1);
  records_.push_back({id, stage, range, std::move(unique)});
  return id;
}

bool ProvRegistry::contains(ProvId id) const noexcept {
  return id != kNoProv && id <= records_.size();
}

const ProvRecord& ProvRegistry::at(ProvId id) const {
  if (!contains(id)) throw std::logic_error("未知溯源编号");
  return records_[id - 1];
}

// 契约 §7：迭代遍历已登记父边，去重后按编号返回确定的拓扑顺序。
std::vector<ProvId> ProvRegistry::ancestors(ProvId id) const {
  std::vector<ProvId> pending = at(id).parents;
  std::unordered_set<ProvId> seen(pending.begin(), pending.end());
  for (std::size_t i = 0; i < pending.size(); ++i) {
    for (auto parent : at(pending[i]).parents) {
      if (seen.insert(parent).second) pending.push_back(parent);
    }
  }
  std::ranges::sort(pending);
  return pending;
}

// 契约 §7：优先自身区间，再按广度和父节点顺序返回最近的来源。
std::optional<SourceRange> ProvRegistry::source_of(ProvId id) const {
  const auto& record = at(id);
  if (record.range) return record.range;
  std::vector<ProvId> pending = record.parents;
  std::unordered_set<ProvId> seen(pending.begin(), pending.end());
  for (std::size_t i = 0; i < pending.size(); ++i) {
    const auto& candidate = at(pending[i]);
    if (candidate.range) return candidate.range;
    for (auto parent : candidate.parents) {
      if (seen.insert(parent).second) pending.push_back(parent);
    }
  }
  return std::nullopt;
}

std::map<ProvId, SourceRange> ProvRegistry::source_map() const {
  std::map<ProvId, SourceRange> result;
  for (const auto& record : records_) {
    if (record.range) result.emplace(record.id, *record.range);
  }
  return result;
}

std::string_view stage_name(Stage stage) {
  switch (stage) {
    case Stage::Source: return "source";
    case Stage::Token: return "token";
    case Stage::Parse: return "parse";
    case Stage::Symbol: return "symbol";
    case Stage::Quad: return "quad";
    case Stage::Opt: return "opt";
    case Stage::PCode: return "pcode";
    case Stage::Wasm: return "wasm";
    case Stage::Run: return "run";
  }
  throw std::logic_error("未知溯源阶段");
}

namespace {

void write_pos(std::ostream& out, SourcePos pos) {
  out << "{\"line\":" << pos.line << ",\"col\":" << pos.col << ",\"offset\":" << pos.offset << '}';
}

void write_range(std::ostream& out, const std::optional<SourceRange>& range) {
  if (!range) {
    out << "null";
    return;
  }
  out << "{\"file\":" << range->file << ",\"begin\":";
  write_pos(out, range->begin);
  out << ",\"end\":";
  write_pos(out, range->end);
  out << '}';
}

}  // namespace

// 契约 §10：输出 prov 数组值，字段和记录顺序固定。
std::string prov_json(const ProvRegistry& registry) {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << '[';
  for (const auto& record : registry.records()) {
    if (record.id != 1) out << ',';
    out << "{\"id\":" << record.id << ",\"stage\":\"" << stage_name(record.stage)
        << "\",\"range\":";
    write_range(out, record.range);
    out << ",\"parents\":[";
    for (std::size_t i = 0; i < record.parents.size(); ++i) {
      if (i != 0) out << ',';
      out << record.parents[i];
    }
    out << "]}";
  }
  out << ']';
  return out.str();
}

}  // namespace pl0::explain
