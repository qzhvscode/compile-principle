#pragma once
#include <iosfwd>

#include "program.hpp"

namespace pl0::backend {
Program compile_ir(std::istream& input, bool optimize = false, std::istream* rules = nullptr);
Program read_code(std::istream& input);
void write_code(const Program& program, std::ostream& out);
void check_program(const Program& program);
}  // namespace pl0::backend
