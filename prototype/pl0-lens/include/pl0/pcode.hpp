#pragma once

#include "pl0/translation.hpp"

namespace pl0 {

enum class Opcode { Lit, Opr, Lod, Sto, Cal, Int, Jmp, Jpc, Red, Wrt };

struct Instruction {
    Opcode opcode;
    int level;
    std::int64_t argument;
    Span source;
};

using Code = std::vector<Instruction>;

struct ExecutionLimits {
    std::size_t steps = 1'000'000;
    std::size_t stackSlots = 65'536;
};

struct RuntimeError {
    std::size_t pc;
    Span source;
    const char* message;
};

Code generatePcode(const Translation& translation);
void dumpPcode(std::ostream& out, const Code& code);
std::optional<RuntimeError> execute(const Code& code, std::istream& input, std::ostream& output,
                                    std::ostream* trace = nullptr, ExecutionLimits limits = {});

}  // namespace pl0
