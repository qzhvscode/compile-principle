#include "pl0/translation.hpp"

#include <algorithm>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace pl0;

namespace {

void check(bool condition, std::string_view detail) {
    if (!condition) throw std::runtime_error(std::string(detail));
}

// Models the syntax actions for two nested procedures and a sibling declaration.
Translation nested() {
    Translator t;
    t.declareVariable("sum", {2, 5});
    t.beginProcedure("accumulate", {3, 11}, 1);
    t.declareParameter("k", {3, 22});
    t.beginProcedure("add", {4, 13}, 0);
    t.beginBody({5, 3});
    const auto sum = t.value("sum", {5, 16});
    const auto k = t.value("k", {5, 22});
    t.assign("sum", {5, 9}, t.binary(QOp::Add, sum, k, {5, 20}));
    t.endProcedure({5, 24});
    t.beginBody({6, 3});
    t.call("add", {6, 14}, {});
    t.endProcedure({6, 18});
    t.beginProcedure("shadow", {7, 11}, 0);
    t.declareConstant("sum", 21, {8, 9});
    t.beginBody({9, 1});
    t.write(t.value("sum", {9, 13}), {9, 7});
    t.endProcedure({9, 18});
    t.beginBody({10, 1});
    t.call("accumulate", {10, 12}, {Operand::constant(3)});
    t.write(t.value("sum", {10, 33}), {10, 27});
    return t.finish({10, 38});
}

Translation arithmetic() {
    Translator t;
    t.beginBody({2, 1});
    const auto product = t.binary(QOp::Mul, Operand::constant(2), Operand::constant(3), {2, 16});
    const auto total = t.binary(QOp::Add, Operand::constant(1), product, {2, 14});
    t.write(total, {2, 7});
    return t.finish({2, 20});
}

Translation control() {
    Translator t;
    t.declareVariable("x", {2, 5});
    t.beginBody({3, 1});
    const auto head = t.nextQuad();
    const auto x = t.value("x", {4, 9});
    const auto loop = t.branch(QOp::Jgt, x, Operand::constant(0), {4, 11});
    t.backpatch(loop.whenTrue, t.nextQuad());
    const auto odd = t.branch(QOp::Jodd, t.value("x", {5, 12}), {}, {5, 8});
    t.backpatch(odd.whenTrue, t.nextQuad());
    t.write(Operand::constant(1), {5, 19});
    const auto thenExit = t.jump({5, 27});
    t.backpatch(odd.whenFalse, t.nextQuad());
    t.write(Operand::constant(0), {5, 33});
    const auto afterElse = t.jump({5, 41});
    t.backpatch(t.merge(thenExit, afterElse), t.nextQuad());
    t.assign("x", {6, 5}, t.binary(QOp::Sub, x, Operand::constant(1), {6, 12}));
    t.backpatch(t.jump({7, 3}), head);
    t.backpatch(loop.whenFalse, t.nextQuad());
    return t.finish({8, 1});
}

void checkDiagnostics() {
    Translator t;
    t.declareConstant("c", 0, {2, 7});
    t.declareVariable("v", {3, 5});
    t.declareVariable("v", {3, 8});
    t.declareVariable("unused", {3, 11});
    t.beginProcedure("p", {4, 11}, 1);
    t.declareParameter("arg", {4, 13});
    t.beginBody({5, 1});
    t.call("p", {5, 12}, {t.value("arg", {5, 14})});
    t.endProcedure({5, 20});
    t.beginBody({6, 1});
    t.write(t.value("unknown", {6, 8}), {6, 2});
    t.read("c", {7, 6});
    t.call("v", {8, 6}, {});
    t.write(t.value("p", {9, 7}), {9, 1});
    t.call("p", {10, 6}, {});
    t.write(t.binary(QOp::Div, Operand::constant(1), t.value("c", {11, 9}), {11, 8}), {11, 1});
    const auto result = t.finish({12, 1});
    check(!result.ok(), "invalid input accepted");
    const auto hasCode = [&](std::string_view code) {
        return std::ranges::any_of(result.diagnostics, [&](const Diagnostic& d) { return d.code == code; });
    };
    for (const auto code : {"S01", "S02", "S03", "S04", "S05", "S06", "S07", "S08"}) {
        check(hasCode(code), code);
    }
    check(result.procedures[1].quads.at(2).op == QOp::Call, "self recursion was not bound");
}

void verify(std::string_view name) {
    if (name == "diagnostics") {
        checkDiagnostics();
    } else if (name == "C13") {
        const auto result = arithmetic();
        const auto& q = result.procedures[0].quads;
        check(result.ok() && q.size() == 5, "arithmetic instruction count");
        check(q[1].op == QOp::Mul && q[2].op == QOp::Add && q[3].op == QOp::Write, "evaluation sequence");
        check(q[2].a2.kind == Operand::Kind::Temp && q[2].a2.value == q[1].result.value, "temporary dependency");
    } else if (name == "C14") {
        const auto result = control();
        const auto& q = result.procedures[0].quads;
        const auto target = [&](std::size_t i, int expected) {
            check(q.at(i).result.kind == Operand::Kind::Label && q.at(i).result.value == expected,
                  "incorrect control-flow target");
        };
        target(1, 3);
        target(2, 12);
        target(3, 5);
        target(4, 7);
        target(6, 9);
        target(8, 9);
        target(11, 1);
        check(std::ranges::any_of(result.patches, [](const PatchEvent& p) {
            return p.operation == "merge" && p.sites.size() == 2;
        }), "missing merge event");
    } else {
        const auto result = nested();
        check(result.ok(), "valid nested procedures rejected");
        if (name == "C06") {
            std::ostringstream out;
            dumpXref(out, result);
            check(out.str().find("sum var decl=2:5 level=0 offset=3") != std::string::npos,
                  "missing outer declaration");
            check(out.str().find("read 5:16 L=2") != std::string::npos, "missing use with level difference");
            check(out.str().find("write 5:9 L=2") != std::string::npos, "missing nonlocal write");
        } else if (name == "C07") {
            check(result.symbols[4].shadowedDeclarations.size() == 0 &&
                  result.symbols[5].shadowedDeclarations.at(0).line == 2, "shadowed declaration");
            check(result.references.back().symbol == 0, "scope did not close");
        } else if (name == "C11") {
            check(result.references.at(0).levelDifference == 2, "nonlocal sum");
            check(result.references.at(1).levelDifference == 1, "nonlocal k");
            check(result.procedures[2].parent == 1, "parent procedure");
        } else if (name == "C12") {
            const auto& main = result.procedures.front().quads;
            check(result.symbols[2].offset == 3 && result.procedures[1].arity == 1, "parameter slot");
            check(main[1].op == QOp::Param && main[1].a1.value == 3 && main[2].op == QOp::Call,
                  "parameter and call sequence");
        } else {
            throw std::runtime_error("unknown test");
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 2) throw std::runtime_error("pass a CTest case or --dump=xref|quad|backpatch");
        const std::string_view option = argv[1];
        if (option == "--dump=xref") dumpXref(std::cout, nested());
        else if (option == "--dump=quad") dumpQuads(std::cout, arithmetic());
        else if (option == "--dump=backpatch") {
            const auto result = control();
            dumpQuads(std::cout, result);
            dumpBackpatch(std::cout, result);
        } else verify(option);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
