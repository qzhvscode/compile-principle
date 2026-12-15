#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace pl0::cminus {

struct BnfCandidate {
  unsigned rule;
  unsigned alternative;
  bool operator==(const BnfCandidate&) const = default;
};

struct BnfMapping {
  BnfCandidate original;
  bool credits_coverage;  ///< 公共前缀可以只映射，计数留给实际决定候选的产生式。
};

std::span<const unsigned> bnf_alternative_counts() noexcept;
std::span<const BnfMapping> original_candidates(std::size_t production);
std::vector<std::size_t> rewritten_productions(BnfCandidate candidate);

class BnfCoverage {
 public:
  BnfCoverage();
  void record(std::size_t production);
  std::size_t hits(BnfCandidate candidate) const;
  std::size_t covered_rules() const;
  std::size_t covered_alternatives() const;

 private:
  std::vector<std::vector<std::size_t>> hits_;
};

std::string cm_coverage_report(const BnfCoverage& coverage);

}  // namespace pl0::cminus
