#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "pl0/quad.hpp"

namespace pl0::ir {

class QuadBuilder;

/// 位置链与创建它的函数绑定。默认构造的空链可用于任意活跃函数。
class PatchList {
 public:
  PatchList() = default;
  std::span<const std::uint32_t> sites() const noexcept { return sites_; }

 private:
  friend class QuadBuilder;
  struct FunctionTag {};

  PatchList(std::shared_ptr<const FunctionTag> owner, std::vector<std::uint32_t> sites);

  std::shared_ptr<const FunctionTag> owner_;
  std::vector<std::uint32_t> sites_;
};

enum class PatchOp { MakeList, Merge, Backpatch };

struct PatchChange {
  std::uint32_t index;
  Operand before;
  Operand after;
};

struct PatchEntry {
  std::size_t seq;
  PatchOp op;
  SymId proc;
  ProvId prov;
  std::vector<std::vector<std::uint32_t>> inputs;
  std::vector<std::uint32_t> sites;
  std::optional<std::uint32_t> target;
  std::vector<PatchChange> changes;
};

/// 生成阶段的四元式和回填账本。每个过程编号只能用于一个函数。
class QuadBuilder {
 public:
  QuadBuilder() = default;
  QuadBuilder(const QuadBuilder&) = delete;
  QuadBuilder& operator=(const QuadBuilder&) = delete;
  QuadBuilder(QuadBuilder&&) = default;
  QuadBuilder& operator=(QuadBuilder&&) = default;

  void begin_function(SymId proc, std::int32_t level);
  void end_function();
  std::uint32_t nextquad() const;
  Operand newtemp();
  std::uint32_t emit(QOp op, Operand a1 = {}, Operand a2 = {}, Operand res = {},
                     ProvId prov = kNoProv);

  PatchList makelist(std::uint32_t site, ProvId prov = kNoProv);
  PatchList merge(const PatchList& a, const PatchList& b, ProvId prov = kNoProv);
  void backpatch(const PatchList& list, std::uint32_t target, ProvId prov = kNoProv);

  const std::vector<PatchEntry>& ledger() const noexcept { return ledger_; }
  Module finish_module(std::vector<Symbol> symbols) const;

 private:
  struct Active {
    Function function;
    std::int64_t next_temp = 0;
    std::shared_ptr<const PatchList::FunctionTag> owner;
    std::optional<SymId> parent;
  };

  struct Archived {
    Function function;
    std::optional<SymId> parent;
  };

  const Active& current() const;
  Active& current();
  void require_pending(std::uint32_t site) const;
  void require_pending(const PatchList& list) const;

  std::vector<Active> stack_;
  std::map<SymId, Archived> finished_;
  std::vector<PatchEntry> ledger_;
};

}  // namespace pl0::ir
