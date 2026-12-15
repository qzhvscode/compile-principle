#include "grammar.hpp"

#include <stdexcept>

namespace pl0::cminus {

std::string_view embedded_cminus_grammar() noexcept {
  constexpr std::string_view text =
#include "cminus_grammar_text.inc"
      ;
  return text;
}

const grammar::Grammar& cminus_grammar() {
  static const auto value = [] {
    grammar::Grammar loaded;
    std::string error;
    if (!grammar::Grammar::load_text(embedded_cminus_grammar(), loaded, error)) {
      throw std::logic_error(error);
    }
    return loaded;
  }();
  return value;
}

std::string_view cminus_token_name(TokenKind kind) noexcept {
  switch (kind) {
    case TokenKind::Eq: return "==";
    case TokenKind::Ne: return "!=";
    case TokenKind::Assign: return "=";
    case TokenKind::Integer: return "NUM";
    default: return token_kind_name(kind);
  }
}

std::optional<CmActionId> cminus_action(std::string_view name) noexcept {
  for (auto value = std::uint16_t{1001}; value < static_cast<std::uint16_t>(CmActionId::Count_); ++value) {
    const auto id = static_cast<CmActionId>(value);
    if (cm_action_name(id).substr(1) == name) return id;
  }
  return std::nullopt;
}

}  // namespace pl0::cminus
