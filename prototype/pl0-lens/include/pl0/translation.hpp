#pragma once

#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace pl0 {

using SymbolId = std::size_t;
using ProcId = std::size_t;

struct Span {
    int line = 1;
    int column = 1;
    int length = 1;
};

enum class SymKind { Constant, Variable, Parameter, Procedure };
enum class Use { Read, Write, Call };
enum class Severity { Note, Warning, Error };

struct Symbol {
    std::string name;
    SymKind kind;
    ProcId owner;
    int level;
    Span declaration;
    std::optional<int> offset;
    std::optional<std::int32_t> value;
    std::optional<ProcId> procedure;
    std::vector<Span> shadowedDeclarations;
};

struct Reference {
    SymbolId symbol;
    Span source;
    Use use;
    int levelDifference;
};

struct Diagnostic {
    std::string_view code;
    Severity severity;
    Span source;
    std::string subject;
};

enum class QOp {
    Add, Sub, Mul, Div, Neg, Assign,
    Jlt, Jle, Jgt, Jge, Jeq, Jne, Jodd, Jmp,
    Param, Call, Ret, Read, Write, Enter
};

struct Operand {
    enum class Kind { None, Constant, Symbol, Temp, Label };
    Kind kind = Kind::None;
    std::int64_t value = 0;
    static Operand constant(std::int32_t value);
};

struct Quad {
    QOp op;
    Operand a1, a2, result;
    Span source;
};

struct Procedure {
    ProcId id;
    std::optional<ProcId> parent;
    int level;
    int nextOffset = 3;
    std::size_t arity = 0;
    std::vector<Quad> quads;
    std::size_t tempCount = 0;
};

struct PatchSite {
    ProcId procedure;
    std::size_t quad;
};

using PatchList = std::vector<PatchSite>;

struct Condition {
    PatchList whenTrue, whenFalse;
};

struct PatchEvent {
    std::string_view operation;
    PatchList sites;
    std::optional<std::size_t> target;
};

struct Translation {
    std::vector<Symbol> symbols;
    std::vector<Reference> references;
    std::vector<Procedure> procedures;
    std::vector<Diagnostic> diagnostics;
    std::vector<PatchEvent> patches;
    bool ok() const;
};

class Translator {
public:
    Translator();
    void declareConstant(std::string name, std::int32_t value, Span source);
    void declareVariable(std::string name, Span source);
    void beginProcedure(std::string name, Span source, std::size_t arity);
    void declareParameter(std::string name, Span source);
    void beginBody(Span source);
    void endProcedure(Span source);

    Operand value(std::string_view name, Span source);
    Operand unaryMinus(Operand operand, Span source);
    Operand binary(QOp op, Operand lhs, Operand rhs, Span source);
    void assign(std::string_view name, Span source, Operand operand);
    void read(std::string_view name, Span source);
    void write(Operand operand, Span source);
    void call(std::string_view name, Span source, const std::vector<Operand>& arguments);

    std::size_t nextQuad() const;
    Condition branch(QOp op, Operand lhs, Operand rhs, Span source);
    PatchList jump(Span source);
    PatchList merge(PatchList first, const PatchList& second);
    void backpatch(const PatchList& sites, std::size_t target);
    Translation finish(Span source);

private:
    struct Scope {
        ProcId procedure;
        std::unordered_map<std::string, SymbolId> names;
        std::size_t declaredParameters = 0;
        std::vector<std::optional<std::int32_t>> knownTemps;
    };
    Translation result_;
    std::vector<Scope> scopes_;

    Procedure& current();
    std::optional<SymbolId> lookup(std::string_view name) const;
    std::optional<SymbolId> declare(Symbol symbol);
    void declareSlot(std::string name, Span source, SymKind kind);
    std::optional<SymbolId> reference(std::string_view name, Span source, Use use);
    void report(std::string_view code, Severity severity, Span source, std::string subject);
    void emit(QOp op, Operand a1, Operand a2, Operand result, Span source);
    std::string suggestion(std::string_view name) const;
    std::optional<std::int32_t> knownValue(Operand operand) const;
    Operand temporary(std::optional<std::int32_t> known);
    PatchList makeList(std::size_t index);
};

void dumpXref(std::ostream& output, const Translation& translation);
void dumpQuads(std::ostream& output, const Translation& translation);
void dumpBackpatch(std::ostream& output, const Translation& translation);

}  // namespace pl0
