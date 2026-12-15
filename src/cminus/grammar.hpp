#pragma once

#include <string_view>

#include "../grammar/grammar.hpp"
#include "pl0/cminus_event.hpp"

namespace pl0::cminus {

std::string_view embedded_cminus_grammar() noexcept;
const grammar::Grammar& cminus_grammar();
std::string_view cminus_token_name(TokenKind kind) noexcept;
std::optional<CmActionId> cminus_action(std::string_view name) noexcept;
constexpr std::uint16_t event_rule(std::uint16_t grammar_rule) noexcept {
  return static_cast<std::uint16_t>(grammar_rule + 1000);
}

}  // namespace pl0::cminus
