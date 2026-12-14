#pragma once

#include "pl0/translation.hpp"

namespace pl0 {

// Integration frontend for the teaching grammar. The team frontend can
// replace this adapter while continuing to drive Translator directly.
Translation compileSource(std::string_view source);

}  // namespace pl0
