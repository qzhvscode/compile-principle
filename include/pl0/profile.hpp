#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace pl0 {

enum class Profile : std::uint8_t { Basic = 0, Advanced = 1 };

constexpr std::string_view profile_name(Profile profile) noexcept {
  return profile == Profile::Advanced ? "advanced" : "basic";
}

constexpr std::optional<Profile> parse_profile(std::string_view name) noexcept {
  if (name == "basic") return Profile::Basic;
  if (name == "advanced") return Profile::Advanced;
  return std::nullopt;
}

}  // namespace pl0
