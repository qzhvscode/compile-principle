#include "bnf_map.hpp"

#include <algorithm>
#include <array>
#include <sstream>
#include <stdexcept>
#include <string_view>

#include "grammar.hpp"

namespace pl0::cminus {
namespace {
constexpr std::array<unsigned, 29> kCounts{
    1, 2, 2, 2, 2, 1, 2, 2, 2, 1, 2, 2, 5, 2, 2,
    1, 2, 2, 2, 2, 6, 2, 2, 2, 2, 4, 1, 2, 2,
};

const auto& mappings() {
  static const auto value = [] {
    std::vector<std::string> lines;
    std::istringstream grammar_text{std::string(embedded_cminus_grammar())};
    for (std::string line; std::getline(grammar_text, line);) lines.push_back(std::move(line));

    std::vector<std::vector<BnfMapping>> rows;
    for (const auto& production : cminus_grammar().productions()) {
      const std::string_view line = lines.at(production.line - 1);
      const auto label = line.find("# BNF ");
      if (label == line.npos) throw std::logic_error("缺少 C− BNF 映射");
      std::istringstream entries{std::string(line.substr(label + 6))};
      std::vector<BnfMapping> row;
      for (std::string entry; entries >> entry;) {
        const bool credit = entry.front() != '~';
        std::istringstream pair(credit ? entry : entry.substr(1));
        BnfCandidate candidate{};
        char dot = 0;
        if (!(pair >> candidate.rule >> dot >> candidate.alternative) || dot != '.' ||
            pair.peek() != std::char_traits<char>::eof() ||
            candidate.rule == 0 || candidate.rule > kCounts.size() ||
            candidate.alternative == 0 || candidate.alternative > kCounts[candidate.rule - 1]) {
          throw std::logic_error("无效的 C− BNF 映射 " + entry);
        }
        row.push_back({candidate, credit});
      }
      if (row.empty()) throw std::logic_error("C− BNF 映射为空");
      rows.push_back(std::move(row));
    }
    return rows;
  }();
  return value;
}
}  // namespace

std::span<const unsigned> bnf_alternative_counts() noexcept { return kCounts; }

std::span<const BnfMapping> original_candidates(std::size_t production) {
  return mappings().at(production);
}

std::vector<std::size_t> rewritten_productions(BnfCandidate candidate) {
  std::vector<std::size_t> result;
  for (const auto& production : cminus_grammar().productions()) {
    if (std::ranges::any_of(original_candidates(production.index),
                            [&](const auto& mapping) { return mapping.original == candidate; })) {
      result.push_back(production.index);
    }
  }
  return result;
}

BnfCoverage::BnfCoverage() {
  for (const auto count : kCounts) hits_.emplace_back(count);
}

void BnfCoverage::record(std::size_t production) {
  for (const auto& [original, credit] : original_candidates(production)) {
    if (credit) ++hits_[original.rule - 1][original.alternative - 1];
  }
}

std::size_t BnfCoverage::hits(BnfCandidate candidate) const {
  return hits_.at(candidate.rule - 1).at(candidate.alternative - 1);
}

std::size_t BnfCoverage::covered_rules() const {
  return static_cast<std::size_t>(std::ranges::count_if(hits_, [](const auto& row) {
    return std::ranges::any_of(row, [](auto value) { return value != 0; });
  }));
}

std::size_t BnfCoverage::covered_alternatives() const {
  std::size_t total = 0;
  for (const auto& row : hits_) {
    total += static_cast<std::size_t>(std::ranges::count_if(row, [](auto value) { return value != 0; }));
  }
  return total;
}

std::string cm_coverage_report(const BnfCoverage& coverage) {
  std::ostringstream output;
  std::size_t total = 0;
  for (const auto count : kCounts) total += count;
  output << "BNF 规则 " << coverage.covered_rules() << '/' << kCounts.size()
         << "，候选 " << coverage.covered_alternatives() << '/' << total << '\n';
  for (unsigned rule = 1; rule <= kCounts.size(); ++rule) {
    output << rule;
    for (unsigned alternative = 1; alternative <= kCounts[rule - 1]; ++alternative) {
      output << ' ' << rule << '.' << alternative << '=' << coverage.hits({rule, alternative});
    }
    output << '\n';
  }
  return output.str();
}

}  // namespace pl0::cminus
