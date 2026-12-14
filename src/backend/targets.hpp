#pragma once
#include <iosfwd>

#include "program.hpp"

namespace pl0::backend {
// wasm 输出是二进制，文件流需加 std::ios::binary。
void emit_target(const Program& program, const std::string& target, std::ostream& out,
                 bool lifted = false);
}  // namespace pl0::backend
