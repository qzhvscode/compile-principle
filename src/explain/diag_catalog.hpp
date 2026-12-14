#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "pl0/diag.hpp"

namespace pl0::explain {

struct DiagCatalogEntry {
  DiagCode code;
  Severity severity;
  std::string_view rule;
  std::string_view title;
  std::string_view example;
  std::string_view hint;
};

std::span<const DiagCatalogEntry> diag_catalog() noexcept;
std::optional<DiagCatalogEntry> explain_code(DiagCode code) noexcept;
std::string explain_code_text(DiagCode code);
std::string_view severity_name(Severity severity) noexcept;

}  // namespace pl0::explain
