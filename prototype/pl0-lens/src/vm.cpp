#include "pl0/pcode.hpp"

#include <bit>
#include <charconv>
#include <istream>
#include <ostream>

namespace pl0 {
namespace {

struct VmFault { const char* message; };

std::int32_t wrap(std::int64_t value) {
    return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(value));
}

class Machine {
public:
    Machine(const Code& code, std::istream& input, std::ostream& output,
            std::ostream* trace, ExecutionLimits limits)
        : code_(code), input_(input), output_(output), trace_(trace), limits_(limits) {}

    std::optional<RuntimeError> run() {
        std::size_t instruction = 0;
        Span source;
        try {
            ensure(2);
            stack_[2] = -1;
            for (std::size_t step = 0; pc_ != -1; ++step) {
                if (pc_ < 0 || static_cast<std::size_t>(pc_) >= code_.size()) {
                    throw VmFault{"invalid instruction address"};
                }
                instruction = static_cast<std::size_t>(pc_);
                const auto& inst = code_[instruction];
                source = inst.source;
                if (step >= limits_.steps) throw VmFault{"execution step limit exceeded"};
                ++pc_;
                if (trace_) *trace_ << "pc=" << instruction << " B=" << base_ << " T=" << top_;
                executeOne(inst);
                if (trace_) *trace_ << " -> P=" << pc_ << " B=" << base_ << " T=" << top_ << '\n';
            }
        } catch (const VmFault& fault) {
            if (trace_) *trace_ << '\n';
            return RuntimeError{instruction, source, fault.message};
        }
        return std::nullopt;
    }

private:
    const Code& code_;
    std::istream& input_;
    std::ostream& output_;
    std::ostream* trace_;
    ExecutionLimits limits_;
    std::vector<std::int32_t> stack_;
    std::int64_t pc_ = 0;
    std::int64_t base_ = 0;
    std::int64_t top_ = -1;

    void ensure(std::int64_t index) {
        if (index < 0 || static_cast<std::size_t>(index) >= limits_.stackSlots) {
            throw VmFault{"stack capacity exceeded"};
        }
        if (static_cast<std::size_t>(index) >= stack_.size()) stack_.resize(index + 1);
    }

    std::int32_t& active(std::int64_t index) {
        if (index < 0 || index > top_) throw VmFault{"invalid active stack slot"};
        return stack_.at(index);
    }

    std::int64_t lexicalBase(int level) {
        if (level < 0) throw VmFault{"invalid lexical level difference"};
        auto frame = base_;
        for (int i = 0; i < level; ++i) {
            const auto parent = active(frame);
            if (parent < 0 || parent >= frame) throw VmFault{"invalid static link"};
            frame = parent;
        }
        return frame;
    }

    std::int32_t& slot(const Instruction& inst) {
        const auto address = lexicalBase(inst.level) + inst.argument;
        if (trace_) *trace_ << " slot=" << address << " L=" << inst.level;
        return active(address);
    }

    void push(std::int32_t value) {
        ensure(top_ + 1);
        stack_[++top_] = value;
    }

    std::int32_t pop() {
        const auto value = active(top_);
        --top_;
        return value;
    }

    std::int32_t readInteger() {
        std::string word;
        if (!(input_ >> word)) throw VmFault{"expected integer input"};
        const char* begin = word.data();
        const char* end = begin + word.size();
        if (*begin == '+' && begin + 1 != end && begin[1] >= '0' && begin[1] <= '9') ++begin;
        std::int32_t value{};
        const auto parsed = std::from_chars(begin, end, value);
        if (parsed.ec != std::errc{} || parsed.ptr != end) throw VmFault{"invalid integer input"};
        return value;
    }

    void operate(std::int64_t op) {
        if (op == 0) {
            const auto returnAddress = active(base_ + 2);
            const auto caller = active(base_ + 1);
            top_ = base_ - 1;
            pc_ = returnAddress;
            base_ = caller;
        } else if (op == 1 || op == 6) {
            const std::int64_t value = pop();
            push(op == 1 ? wrap(-value) : value % 2 != 0);
        } else {
            const std::int64_t rhs = pop();
            const std::int64_t lhs = pop();
            switch (op) {
                case 2: push(wrap(lhs + rhs)); break;
                case 3: push(wrap(lhs - rhs)); break;
                case 4: push(wrap(lhs * rhs)); break;
                case 5:
                    if (rhs == 0) throw VmFault{"division by zero"};
                    push(wrap(lhs / rhs));
                    break;
                case 8: push(lhs == rhs); break;
                case 9: push(lhs != rhs); break;
                case 10: push(lhs < rhs); break;
                case 11: push(lhs >= rhs); break;
                case 12: push(lhs > rhs); break;
                case 13: push(lhs <= rhs); break;
                default: throw VmFault{"invalid OPR subcode"};
            }
        }
    }

    void executeOne(const Instruction& inst) {
        const auto arg = inst.argument;
        switch (inst.opcode) {
            case Opcode::Lit: push(wrap(arg)); break;
            case Opcode::Opr: operate(arg); break;
            case Opcode::Lod: push(slot(inst)); break;
            case Opcode::Sto: {
                const auto value = pop();
                slot(inst) = value;
                break;
            }
            case Opcode::Cal: {
                const auto parent = lexicalBase(inst.level);
                const auto frame = top_ + 1;
                ensure(frame + 2);
                stack_[frame] = static_cast<std::int32_t>(parent);
                stack_[frame + 1] = static_cast<std::int32_t>(base_);
                stack_[frame + 2] = static_cast<std::int32_t>(pc_);
                if (trace_) *trace_ << " SL=" << parent << " DL=" << base_ << " RA=" << pc_;
                base_ = frame;
                pc_ = arg;
                break;
            }
            case Opcode::Int:
                if (arg > 0) ensure(top_ + arg);
                if (top_ + arg < base_ - 1) throw VmFault{"invalid stack adjustment"};
                top_ += arg;
                break;
            case Opcode::Jmp: pc_ = arg; break;
            case Opcode::Jpc: if (pop() == 0) pc_ = arg; break;
            case Opcode::Red: slot(inst) = readInteger(); break;
            case Opcode::Wrt: output_ << pop() << '\n'; break;
        }
    }
};

}  // namespace

std::optional<RuntimeError> execute(const Code& code, std::istream& input, std::ostream& output,
                                    std::ostream* trace, ExecutionLimits limits) {
    return Machine(code, input, output, trace, limits).run();
}

}  // namespace pl0
