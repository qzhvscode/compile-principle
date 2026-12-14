#pragma once

#include <string_view>

namespace pl0 {

#ifdef PL0_VERSION
inline constexpr std::string_view kVersion = PL0_VERSION;
#else
inline constexpr std::string_view kVersion = "0.0.0-dev";
#endif

}  // namespace pl0
