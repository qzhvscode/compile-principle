#pragma once

// src/parse/coverage.hpp —— 产生式覆盖率（合规 C02 的证据）。
//
// 【为什么从事件流统计】
//   四个引擎都会发出同一条规范事件流（契约 §4），而事件流是语法树的函数：
//   Enter/Exit 标出非终结符，Token/Action 标出叶子与动作。一个非终结符的
//   候选式在这份文法里**形状互不相同**（LL(1)），所以按「子节点槽序列」就能
//   唯一确定用的是哪条产生式 —— 这就是覆盖率统计的全部依据。
//
//   这样统计的好处：与具体引擎无关。递归下降、LL(1)、SLR、算符优先谁跑出来的
//   事件流都能算，四个引擎的覆盖结果应当完全一致（对拍的一部分）。
//
// 【C02 的「分支」怎么算】
//   大纲 EBNF 里每个 `[ ]`、`{ }` 在严格文法里都展开成了两条产生式
//   （例如 ConstOpt 有「有 const」与空产生式两条）。所以产生式 100% 覆盖
//   等价于大纲的每个可选/重复分支都走到了。

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "pl0/event.hpp"

namespace pl0::parse {

/// 一条严格文法产生式（事件槽形式）在语料里的使用次数。
struct CoverageEntry {
  pl0::NontermId lhs{};
  std::size_t size = 0;   ///< 右部槽数（0 = 空产生式）
  std::size_t count = 0;  ///< 被用到几次
};

/// 收集产生式使用次数的事件接收器。
class ProductionCoverage final : public EventSink {
 public:
  ProductionCoverage();

  void on_event(const Event& event) override;

  const std::vector<CoverageEntry>& entries() const noexcept { return entries_; }
  /// 产生式总数（= 表中条目数）。
  std::size_t total() const noexcept { return entries_.size(); }
  /// 至少用到一次的产生式条数。
  std::size_t covered() const noexcept;
  /// 事件流里出现、但在产生式表中找不到对应右部的 Exit 次数。
  /// 正常为 0；非 0 说明事件流与文法对不上，覆盖率数字不可信。
  std::size_t unmatched() const noexcept { return unmatched_; }

  /// 合并另一个统计（同一个语料里的多份程序）。要求两者按同一张产生式表构造。
  void merge(const ProductionCoverage& other);

  /// 报告文本。show_all=false 时只列未覆盖的产生式。
  std::string report(bool show_all) const;

 private:
  struct Slot {
    pl0::EventKind kind{};
    std::uint16_t id = 0;
    bool operator==(const Slot&) const = default;
  };
  struct Frame {
    pl0::NontermId rule{};
    std::vector<Slot> children;
  };

  std::vector<Frame> stack_;
  std::vector<CoverageEntry> entries_;
  std::size_t unmatched_ = 0;
};

}  // namespace pl0::parse
