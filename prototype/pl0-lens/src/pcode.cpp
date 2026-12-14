#include "pl0/pcode.hpp"

#include <array>
#include <ostream>
#include <stdexcept>

namespace pl0 {
namespace {

enum Operator { Return = 0, Neg = 1, Add = 2, Sub = 3, Mul = 4, Div = 5, Odd = 6,
                Eq = 8, Ne = 9, Lt = 10, Ge = 11, Gt = 12, Le = 13 };

int operatorCode(QOp op) {
    switch (op) {
        case QOp::Neg: return Neg;
        case QOp::Add: return Add;
        case QOp::Sub: return Sub;
        case QOp::Mul: return Mul;
        case QOp::Div: return Div;
        case QOp::Jodd: return Odd;
        case QOp::Jeq: return Eq;
        case QOp::Jne: return Ne;
        case QOp::Jlt: return Lt;
        case QOp::Jge: return Ge;
        case QOp::Jgt: return Gt;
        case QOp::Jle: return Le;
        default: throw std::logic_error("quad has no OPR mapping");
    }
}

struct Fixup {
    std::size_t instruction;
    ProcId procedure;
    std::size_t quad;
};

class Generator {
public:
    explicit Generator(const Translation& translation)
        : translation_(translation), addresses_(translation.procedures.size()) {}

    Code generate() {
        const auto& main = translation_.procedures.at(0);
        emit(Opcode::Jmp, 0, 0, main.quads.at(0).source);
        fixups_.push_back({0, 0, 0});
        for (const auto& proc : translation_.procedures) {
            auto& addresses = addresses_.at(proc.id);
            std::vector<Operand> actuals;
            for (const auto& quad : proc.quads) {
                addresses.push_back(code_.size());
                if (!actuals.empty() && quad.op != QOp::Param && quad.op != QOp::Call) {
                    throw std::logic_error("expected contiguous Param/Call sequence");
                }
                lower(proc, quad, actuals);
            }
            if (!actuals.empty()) throw std::logic_error("missing Call after Param");
        }
        for (const auto& fixup : fixups_) {
            code_[fixup.instruction].argument = addresses_.at(fixup.procedure).at(fixup.quad);
        }
        return std::move(code_);
    }

private:
    const Translation& translation_;
    Code code_;
    std::vector<std::vector<std::size_t>> addresses_;
    std::vector<Fixup> fixups_;

    void emit(Opcode opcode, int level, std::int64_t argument, Span source) {
        code_.push_back({opcode, level, argument, source});
    }

    void slot(Opcode opcode, const Procedure& proc, Operand operand, Span source) {
        if (operand.kind == Operand::Kind::Temp) {
            if (operand.value < 0 || static_cast<std::size_t>(operand.value) >= proc.tempCount) {
                throw std::logic_error("invalid temporary");
            }
            emit(opcode, 0, proc.nextOffset + operand.value, source);
            return;
        }
        if (operand.kind != Operand::Kind::Symbol) throw std::logic_error("expected stack slot");
        const auto& symbol = translation_.symbols.at(operand.value);
        emit(opcode, proc.level - symbol.level, symbol.offset.value(), source);
    }

    void load(const Procedure& proc, Operand operand, Span source) {
        if (operand.kind == Operand::Kind::Constant) emit(Opcode::Lit, 0, operand.value, source);
        else slot(Opcode::Lod, proc, operand, source);
    }

    void lower(const Procedure& proc, const Quad& q, std::vector<Operand>& actuals) {
        const auto src = q.source;
        switch (q.op) {
            case QOp::Enter:
                emit(Opcode::Int, 0, proc.nextOffset + static_cast<std::int64_t>(proc.tempCount), src);
                // INT preserves the arguments prepared by the caller.
                for (auto offset = 3 + static_cast<std::int64_t>(proc.arity); offset < proc.nextOffset; ++offset) {
                    emit(Opcode::Lit, 0, 0, src);
                    emit(Opcode::Sto, 0, offset, src);
                }
                break;
            case QOp::Param:
                actuals.push_back(q.a1);
                break;
            case QOp::Call: {
                const auto& symbol = translation_.symbols.at(q.result.value);
                const auto callee = symbol.procedure.value();
                if (actuals.size() != translation_.procedures.at(callee).arity ||
                    static_cast<std::int64_t>(actuals.size()) != q.a1.value) {
                    throw std::logic_error("invalid Call arity");
                }
                emit(Opcode::Int, 0, 3, src);
                for (const auto argument : actuals) load(proc, argument, src);
                emit(Opcode::Int, 0, -3 - static_cast<std::int64_t>(actuals.size()), src);
                actuals.clear();
                fixups_.push_back({code_.size(), callee, 0});
                emit(Opcode::Cal, proc.level - symbol.level, 0, src);
                break;
            }
            case QOp::Ret:
                emit(Opcode::Opr, 0, Return, src);
                break;
            case QOp::Assign:
                load(proc, q.a1, src);
                slot(Opcode::Sto, proc, q.result, src);
                break;
            case QOp::Read:
                slot(Opcode::Red, proc, q.result, src);
                break;
            case QOp::Write:
                load(proc, q.a1, src);
                emit(Opcode::Wrt, 0, 0, src);
                break;
            case QOp::Neg: case QOp::Add: case QOp::Sub: case QOp::Mul: case QOp::Div:
                load(proc, q.a1, src);
                if (q.op != QOp::Neg) load(proc, q.a2, src);
                emit(Opcode::Opr, 0, operatorCode(q.op), src);
                slot(Opcode::Sto, proc, q.result, src);
                break;
            case QOp::Jlt: case QOp::Jle: case QOp::Jgt: case QOp::Jge:
            case QOp::Jeq: case QOp::Jne: case QOp::Jodd:
                load(proc, q.a1, src);
                if (q.op != QOp::Jodd) load(proc, q.a2, src);
                emit(Opcode::Opr, 0, operatorCode(q.op), src);
                // JPC consumes the test and skips the following true jump on zero.
                emit(Opcode::Jpc, 0, static_cast<std::int64_t>(code_.size()) + 2, src);
                [[fallthrough]];
            case QOp::Jmp:
                if (q.result.kind != Operand::Kind::Label) throw std::logic_error("expected jump label");
                fixups_.push_back({code_.size(), proc.id, static_cast<std::size_t>(q.result.value)});
                emit(Opcode::Jmp, 0, 0, src);
                break;
        }
    }
};

}  // namespace

Code generatePcode(const Translation& translation) {
    if (!translation.ok()) throw std::invalid_argument("cannot lower translation with errors");
    return Generator(translation).generate();
}

void dumpPcode(std::ostream& out, const Code& code) {
    constexpr std::array names{"LIT", "OPR", "LOD", "STO", "CAL", "INT", "JMP", "JPC", "RED", "WRT"};
    for (std::size_t pc = 0; pc < code.size(); ++pc) {
        const auto& inst = code[pc];
        out << pc << ' ' << names.at(static_cast<std::size_t>(inst.opcode)) << ' '
            << inst.level << ',' << inst.argument << "  " << inst.source.line << ':' << inst.source.column << '\n';
    }
}

}  // namespace pl0
