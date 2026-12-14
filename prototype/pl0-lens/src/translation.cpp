#include "pl0/translation.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <numeric>
#include <ostream>
#include <stdexcept>
#include <utility>

namespace pl0 {
namespace {

std::size_t editDistance(std::string_view lhs, std::string_view rhs) {
    std::vector<std::size_t> row(rhs.size() + 1);
    std::iota(row.begin(), row.end(), 0);
    for (const char a : lhs) {
        auto diagonal = row[0]++;
        for (std::size_t j = 1; j < row.size(); ++j) {
            const auto previous = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1,
                               diagonal + (a != rhs[j - 1])});
            diagonal = previous;
        }
    }
    return row.back();
}

std::int32_t wrap(std::int64_t value) {
    return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(value));
}

bool isJump(QOp op) {
    return op >= QOp::Jlt && op <= QOp::Jmp;
}

std::string_view operationName(QOp op) {
    constexpr std::array names{
        "+", "-", "*", "/", "neg", ":=", "j<", "j<=", "j>", "j>=",
        "j=", "j<>", "jodd", "j", "param", "call", "ret", "read", "write", "enter"
    };
    return names.at(static_cast<std::size_t>(op));
}

std::ostream& operator<<(std::ostream& out, Span span) {
    return out << span.line << ':' << span.column;
}

std::ostream& operator<<(std::ostream& out, Operand operand) {
    switch (operand.kind) {
        case Operand::Kind::None: return out << '-';
        case Operand::Kind::Constant: return out << operand.value;
        case Operand::Kind::Symbol: return out << 's' << operand.value;
        case Operand::Kind::Temp: return out << 't' << operand.value;
        case Operand::Kind::Label: return out << '@' << operand.value;
    }
    throw std::logic_error("invalid operand kind");
}

}  // namespace

Operand Operand::constant(std::int32_t value) {
    return {Kind::Constant, value};
}

bool Translation::ok() const {
    return std::ranges::none_of(diagnostics, [](const Diagnostic& diagnostic) {
        return diagnostic.severity == Severity::Error;
    });
}

Translator::Translator() {
    result_.procedures.push_back({0, std::nullopt, 0, 3, 0, {}, 0});
    scopes_.push_back({0, {}, 0, {}});
}

Procedure& Translator::current() {
    return result_.procedures.at(scopes_.back().procedure);
}

std::optional<SymbolId> Translator::lookup(std::string_view name) const {
    const std::string key(name);
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        const auto found = it->names.find(key);
        if (found != it->names.end()) return found->second;
    }
    return std::nullopt;
}

void Translator::report(std::string_view code, Severity severity, Span source, std::string subject) {
    result_.diagnostics.push_back({code, severity, source, std::move(subject)});
}

std::optional<SymbolId> Translator::declare(Symbol symbol) {
    auto& names = scopes_.back().names;
    if (names.contains(symbol.name)) {
        report("S02", Severity::Error, symbol.declaration, symbol.name);
        return std::nullopt;
    }
    if (const auto outer = lookup(symbol.name)) {
        symbol.shadowedDeclarations.push_back(result_.symbols[*outer].declaration);
        report("S02", Severity::Note, symbol.declaration, symbol.name);
    }
    const auto id = result_.symbols.size();
    names.emplace(symbol.name, id);
    result_.symbols.push_back(std::move(symbol));
    return id;
}

void Translator::declareConstant(std::string name, std::int32_t value, Span source) {
    declare({std::move(name), SymKind::Constant, current().id, current().level,
             source, std::nullopt, value, std::nullopt, {}});
}

void Translator::declareSlot(std::string name, Span source, SymKind kind) {
    auto& proc = current();
    if (declare({std::move(name), kind, proc.id, proc.level, source, proc.nextOffset,
                 std::nullopt, std::nullopt, {}})) {
        ++proc.nextOffset;
    }
}

void Translator::declareVariable(std::string name, Span source) {
    declareSlot(std::move(name), source, SymKind::Variable);
}

void Translator::beginProcedure(std::string name, Span source, std::size_t arity) {
    const auto id = result_.procedures.size();
    const auto parent = current().id;
    const auto level = current().level;
    declare({std::move(name), SymKind::Procedure, parent, level, source,
             std::nullopt, std::nullopt, id, {}});
    result_.procedures.push_back({id, parent, level + 1, 3, arity, {}, 0});
    scopes_.push_back({id, {}, 0, {}});
}

void Translator::declareParameter(std::string name, Span source) {
    ++scopes_.back().declaredParameters;
    declareSlot(std::move(name), source, SymKind::Parameter);
}

void Translator::beginBody(Span source) {
    if (!current().quads.empty() || scopes_.back().declaredParameters != current().arity) {
        throw std::logic_error("body started out of order");
    }
    emit(QOp::Enter, {}, {}, {}, source);
}

void Translator::endProcedure(Span source) {
    if (scopes_.size() < 2) throw std::logic_error("cannot pop the main procedure");
    emit(QOp::Ret, {}, {}, {}, source);
    scopes_.pop_back();
}

std::string Translator::suggestion(std::string_view name) const {
    const std::size_t limit = name.size() < 5 ? 1 : 2;
    std::size_t bestDistance = limit + 1;
    std::string best;
    for (const auto& scope : scopes_) {
        for (const auto& [candidate, id] : scope.names) {
            const auto longer = std::max(name.size(), candidate.size());
            const auto shorter = std::min(name.size(), candidate.size());
            if (longer - shorter > limit) continue;
            const auto distance = editDistance(name, candidate);
            if (distance < bestDistance || (distance == bestDistance && candidate < best)) {
                best = candidate;
                bestDistance = distance;
            }
        }
    }
    return best;
}

std::optional<SymbolId> Translator::reference(std::string_view name, Span source, Use use) {
    const auto id = lookup(name);
    if (!id) {
        auto message = std::string(name);
        const auto candidate = suggestion(name);
        if (!candidate.empty()) message += ": did you mean '" + candidate + "'?";
        report("S01", Severity::Error, source, std::move(message));
        return std::nullopt;
    }
    const auto& symbol = result_.symbols[*id];
    const int difference = current().level - symbol.level;
    result_.references.push_back({*id, source, use, difference});
    const bool procedure = symbol.kind == SymKind::Procedure;
    std::string_view code;
    if (use == Use::Write && !symbol.offset) code = "S03";
    if (use == Use::Call && !procedure) code = "S04";
    if (use == Use::Read && procedure) code = "S05";
    if (code.empty()) return id;
    report(code, Severity::Error, source, std::string(name));
    return std::nullopt;
}

void Translator::emit(QOp op, Operand a1, Operand a2, Operand result, Span source) {
    current().quads.push_back({op, a1, a2, result, source});
}

std::optional<std::int32_t> Translator::knownValue(Operand operand) const {
    if (operand.kind == Operand::Kind::Constant) return static_cast<std::int32_t>(operand.value);
    if (operand.kind == Operand::Kind::Temp) return scopes_.back().knownTemps.at(operand.value);
    return std::nullopt;
}

Operand Translator::temporary(std::optional<std::int32_t> known) {
    scopes_.back().knownTemps.push_back(known);
    return {Operand::Kind::Temp, static_cast<std::int64_t>(current().tempCount++)};
}

Operand Translator::value(std::string_view name, Span source) {
    if (const auto id = reference(name, source, Use::Read)) {
        const auto& symbol = result_.symbols[*id];
        if (symbol.value) return Operand::constant(*symbol.value);
        return {Operand::Kind::Symbol, static_cast<std::int64_t>(*id)};
    }
    return {};
}

Operand Translator::unaryMinus(Operand operand, Span source) {
    if (operand.kind == Operand::Kind::None) return {};
    const auto value = knownValue(operand);
    const auto result = temporary(value ? std::optional{wrap(-std::int64_t{*value})} : std::nullopt);
    emit(QOp::Neg, operand, {}, result, source);
    return result;
}

Operand Translator::binary(QOp op, Operand lhs, Operand rhs, Span source) {
    if (op < QOp::Add || op > QOp::Div) throw std::logic_error("expected binary operator");
    if (lhs.kind == Operand::Kind::None || rhs.kind == Operand::Kind::None) return {};
    const auto left = knownValue(lhs);
    const auto right = knownValue(rhs);
    std::optional<std::int32_t> known;
    if (op == QOp::Div && right == 0) {
        report("S07", Severity::Warning, source, "constant divisor is zero");
    } else if (left && right) {
        const std::int64_t wideLeft = *left;
        switch (op) {
            case QOp::Add: known = wrap(wideLeft + *right); break;
            case QOp::Sub: known = wrap(wideLeft - *right); break;
            case QOp::Mul: known = wrap(wideLeft * *right); break;
            case QOp::Div: known = wrap(wideLeft / *right); break;
            default: break;
        }
    }
    const auto result = temporary(known);
    emit(op, lhs, rhs, result, source);
    return result;
}

void Translator::assign(std::string_view name, Span source, Operand operand) {
    const auto id = reference(name, source, Use::Write);
    if (id && operand.kind != Operand::Kind::None) {
        emit(QOp::Assign, operand, {}, {Operand::Kind::Symbol, static_cast<std::int64_t>(*id)}, source);
    }
}

void Translator::read(std::string_view name, Span source) {
    if (const auto id = reference(name, source, Use::Write)) {
        emit(QOp::Read, {}, {}, {Operand::Kind::Symbol, static_cast<std::int64_t>(*id)}, source);
    }
}

void Translator::write(Operand operand, Span source) {
    if (operand.kind != Operand::Kind::None) emit(QOp::Write, operand, {}, {}, source);
}

void Translator::call(std::string_view name, Span source, const std::vector<Operand>& arguments) {
    const auto id = reference(name, source, Use::Call);
    if (!id) return;
    const auto procedure = *result_.symbols[*id].procedure;
    const auto expected = result_.procedures[procedure].arity;
    if (expected != arguments.size()) {
        report("S06", Severity::Error, source,
               std::string(name) + ": expected " + std::to_string(expected) +
               ", got " + std::to_string(arguments.size()));
        return;
    }
    if (std::ranges::any_of(arguments, [](Operand a) { return a.kind == Operand::Kind::None; })) return;
    for (const auto argument : arguments) emit(QOp::Param, argument, {}, {}, source);
    emit(QOp::Call, Operand::constant(static_cast<std::int32_t>(arguments.size())), {},
         {Operand::Kind::Symbol, static_cast<std::int64_t>(*id)}, source);
}

std::size_t Translator::nextQuad() const {
    return result_.procedures.at(scopes_.back().procedure).quads.size();
}

PatchList Translator::makeList(std::size_t index) {
    PatchList list{{current().id, index}};
    result_.patches.push_back({"makelist", list, std::nullopt});
    return list;
}

Condition Translator::branch(QOp op, Operand lhs, Operand rhs, Span source) {
    if (op < QOp::Jlt || op > QOp::Jodd) throw std::logic_error("expected comparison");
    const auto index = nextQuad();
    emit(op, lhs, rhs, {}, source);
    return {makeList(index), jump(source)};
}

PatchList Translator::jump(Span source) {
    const auto index = nextQuad();
    emit(QOp::Jmp, {}, {}, {}, source);
    return makeList(index);
}

PatchList Translator::merge(PatchList first, const PatchList& second) {
    first.insert(first.end(), second.begin(), second.end());
    result_.patches.push_back({"merge", first, std::nullopt});
    return first;
}

void Translator::backpatch(const PatchList& sites, std::size_t target) {
    auto& proc = current();
    if (target > nextQuad()) throw std::logic_error("patch target beyond next quad");
    std::vector<std::size_t> indexes;
    indexes.reserve(sites.size());
    for (const auto site : sites) {
        if (site.procedure != proc.id) throw std::logic_error("cross-procedure jump");
        const auto& quad = proc.quads.at(site.quad);
        if (!isJump(quad.op) || quad.result.kind != Operand::Kind::None) {
            throw std::logic_error("patch site must be an unfilled jump");
        }
        indexes.push_back(site.quad);
    }
    std::ranges::sort(indexes);
    if (std::ranges::adjacent_find(indexes) != indexes.end()) throw std::logic_error("duplicate patch site");
    for (const auto index : indexes) {
        proc.quads[index].result = {Operand::Kind::Label, static_cast<std::int64_t>(target)};
    }
    result_.patches.push_back({"backpatch", sites, target});
}

Translation Translator::finish(Span source) {
    if (scopes_.size() != 1) throw std::logic_error("scope left open");
    emit(QOp::Ret, {}, {}, {}, source);
    for (const auto& procedure : result_.procedures) {
        if (procedure.quads.front().op != QOp::Enter) throw std::logic_error("missing procedure entry");
        for (const auto& quad : procedure.quads) {
            if (isJump(quad.op) &&
                (quad.result.kind != Operand::Kind::Label ||
                 quad.result.value >= static_cast<std::int64_t>(procedure.quads.size()))) {
                throw std::logic_error("unresolved jump");
            }
        }
    }
    std::vector<bool> used(result_.symbols.size());
    std::vector<bool> written(result_.symbols.size());
    for (const auto& reference : result_.references) {
        const auto& symbol = result_.symbols[reference.symbol];
        const bool procedure = symbol.kind == SymKind::Procedure;
        if (reference.use == Use::Write && symbol.offset) written[reference.symbol] = true;
        if ((reference.use == Use::Call && procedure) ||
            (reference.use == Use::Read && !procedure)) used[reference.symbol] = true;
    }
    for (SymbolId id = 0; id < used.size(); ++id) {
        if (used[id]) continue;
        const auto& symbol = result_.symbols[id];
        const char* reason = symbol.kind == SymKind::Procedure ? "never called" :
                             written[id] ? "written but never read" : "unused declaration";
        report("S08", Severity::Warning, symbol.declaration, symbol.name + ": " + reason);
    }
    return std::move(result_);
}

void dumpXref(std::ostream& out, const Translation& translation) {
    constexpr std::array kinds{"const", "var", "param", "proc"};
    constexpr std::array uses{"read", "write", "call"};
    std::vector<std::vector<const Reference*>> bySymbol(translation.symbols.size());
    for (const auto& ref : translation.references) bySymbol.at(ref.symbol).push_back(&ref);
    for (SymbolId id = 0; id < translation.symbols.size(); ++id) {
        const auto& symbol = translation.symbols[id];
        out << 's' << id << ' ' << symbol.name << ' ' << kinds[static_cast<std::size_t>(symbol.kind)]
            << " decl=" << symbol.declaration << " level=" << symbol.level << " offset=";
        if (symbol.offset) out << *symbol.offset;
        else out << '-';
        out << '\n';
        for (const auto* ref : bySymbol[id]) {
            out << "  " << uses[static_cast<std::size_t>(ref->use)] << ' ' << ref->source
                << " L=" << ref->levelDifference << '\n';
        }
    }
}

void dumpQuads(std::ostream& out, const Translation& translation) {
    for (const auto& proc : translation.procedures) {
        out << "procedure " << proc.id << " level=" << proc.level << " slots=" << proc.nextOffset << '\n';
        for (std::size_t i = 0; i < proc.quads.size(); ++i) {
            const auto& q = proc.quads[i];
            out << i << " (" << operationName(q.op) << ", " << q.a1 << ", " << q.a2 << ", "
                << q.result << ") " << q.source << '\n';
        }
    }
}

void dumpBackpatch(std::ostream& out, const Translation& translation) {
    for (const auto& event : translation.patches) {
        out << event.operation;
        for (const auto site : event.sites) out << ' ' << site.procedure << ':' << site.quad;
        if (event.target) out << " ? -> " << *event.target;
        out << '\n';
    }
}

}  // namespace pl0
