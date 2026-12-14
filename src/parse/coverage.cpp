// src/parse/coverage.cpp —— 由规范事件流统计产生式覆盖（合规 C02 的证据）。

#include "coverage.hpp"

#include <sstream>
#include <utility>

#include "../explain/event_tools.hpp"

namespace pl0::parse {
namespace {

std::string slot_text(const explain::EventSlot& slot) {
  switch (slot.kind) {
    case EventKind::Enter:
      return std::string(nonterm_name(static_cast<NontermId>(slot.id)));
    case EventKind::Action:
      return "@" + std::string(action_name(static_cast<ActionId>(slot.id)));
    case EventKind::Token:
      return "'" + std::string(token_kind_name(static_cast<TokenKind>(slot.id))) + "'";
    default:
      return "?";
  }
}

std::string production_text(const explain::EventProduction& production) {
  std::ostringstream out;
  out << nonterm_name(production.lhs) << " ->";
  if (production.size == 0) {
    out << " ε";
    return out.str();
  }
  for (const explain::EventSlot& slot : production.slots()) out << ' ' << slot_text(slot);
  return out.str();
}

}  // namespace

ProductionCoverage::ProductionCoverage() {
  for (const explain::EventProduction& production : explain::event_productions()) {
    entries_.push_back(CoverageEntry{production.lhs, production.size, 0});
  }
}

void ProductionCoverage::on_event(const Event& event) {
  switch (event.kind) {
    case EventKind::Enter:
      stack_.push_back(Frame{static_cast<NontermId>(event.id), {}});
      break;
    case EventKind::Exit: {
      if (stack_.empty()) {
        ++unmatched_;
        break;
      }
      Frame frame = std::move(stack_.back());
      stack_.pop_back();

      // 按「子节点槽序列」找唯一匹配的产生式。
      const auto productions = explain::event_productions();
      bool found = false;
      for (std::size_t index = 0; index < productions.size(); ++index) {
        const explain::EventProduction& production = productions[index];
        if (production.lhs != frame.rule || production.size != frame.children.size()) continue;
        bool same = true;
        for (std::size_t slot = 0; slot < production.size; ++slot) {
          const explain::EventSlot& expected = production.rhs[slot];
          if (expected.kind != frame.children[slot].kind || expected.id != frame.children[slot].id) {
            same = false;
            break;
          }
        }
        if (!same) continue;
        ++entries_[index].count;
        found = true;
        break;
      }
      if (!found) ++unmatched_;

      // 归约完成的非终结符对父节点而言就是一个 Enter 槽。
      if (!stack_.empty()) {
        stack_.back().children.push_back(
            Slot{EventKind::Enter, static_cast<std::uint16_t>(frame.rule)});
      }
      break;
    }
    case EventKind::Token: {
      if (stack_.empty()) break;
      const auto kind = event.token != nullptr
                            ? static_cast<std::uint16_t>(event.token->kind)
                            : static_cast<std::uint16_t>(0);
      stack_.back().children.push_back(Slot{EventKind::Token, kind});
      break;
    }
    case EventKind::Action: {
      if (stack_.empty()) break;
      stack_.back().children.push_back(Slot{EventKind::Action, event.id});
      break;
    }
    case EventKind::Error:
      break;
  }
}

std::size_t ProductionCoverage::covered() const noexcept {
  std::size_t count = 0;
  for (const CoverageEntry& entry : entries_) {
    if (entry.count > 0) ++count;
  }
  return count;
}

void ProductionCoverage::merge(const ProductionCoverage& other) {
  const std::size_t count = std::min(entries_.size(), other.entries_.size());
  for (std::size_t i = 0; i < count; ++i) entries_[i].count += other.entries_[i].count;
  unmatched_ += other.unmatched_;
}

std::string ProductionCoverage::report(bool show_all) const {
  std::ostringstream out;
  const auto productions = explain::event_productions();
  out << "产生式覆盖：" << covered() << "/" << total() << "\n\n";
  if (unmatched_ != 0) {
    out << "警告：" << unmatched_ << " 次 Exit 找不到对应产生式，统计不可信。\n\n";
  }

  NontermId current = NontermId::Count_;
  for (std::size_t index = 0; index < entries_.size(); ++index) {
    const CoverageEntry& entry = entries_[index];
    if (!show_all && entry.count != 0) continue;
    if (entry.lhs != current) {
      current = entry.lhs;
      out << nonterm_name(current) << "：\n";
    }
    out << "  [" << (entry.count > 0 ? "√" : " ") << "] " << entry.count << "\t"
        << production_text(productions[index]) << "\n";
  }

  if (!show_all) {
    out << "\n以上为未被任何用例覆盖的产生式。\n";
  }
  return out.str();
}

}  // namespace pl0::parse
