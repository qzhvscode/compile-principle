#include "pl0/source.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace pl0;

namespace {

void check(bool result, const char* description) {
    if (!result) throw std::runtime_error(description);
}

void arithmetic() {
    const auto result = compileSource("program p; begin write(1+2*3, -4/2) end");
    check(result.ok(), "arithmetic rejected");
    const auto& quads = result.procedures.at(0).quads;
    check(quads.size() == 8, "unexpected arithmetic quad count");
    check(quads[1].op == QOp::Mul && quads[2].op == QOp::Add &&
          quads[4].op == QOp::Div && quads[5].op == QOp::Neg, "precedence or signed term");
    check(quads[2].a2.kind == Operand::Kind::Temp &&
          quads[2].a2.value == quads[1].result.value, "operand dependency");
}

void control() {
    const auto result = compileSource(
        "program p; var x,y begin read(x,y); if odd x then if x<=y then write(1) else write(2);"
        "while x<>y do x:=x+1 end"
    );
    check(result.ok(), "control flow rejected");
    const auto& quads = result.procedures[0].quads;
    check(quads.at(3).op == QOp::Jodd, "odd token");
    check(quads.at(4).result.value == 10, "outer if did not skip entire inner if");
    check(quads.at(5).op == QOp::Jle && quads.at(6).result.value == 9, "else did not bind nearest if");
    check(quads.at(10).op == QOp::Jne && quads.at(14).result.value == 10, "loop back edge");
}

void declarations() {
    const auto result = compileSource(
        "program p; const zero:=0, one:=1 var x "
        "procedure first(a,b); begin x:=a+b end;"
        "procedure second(); begin call first(zero,one) end "
        "begin call second; write(x) end"
    );
    check(result.ok() && result.procedures.size() == 3, "sibling declaration or call rejected");
    check(result.procedures[1].arity == 2 && result.procedures[1].nextOffset == 5, "parameter layout");
    const auto& second = result.procedures[2].quads;
    check(second[1].op == QOp::Param && second[1].a1.value == 0 &&
          second[2].op == QOp::Param && second[2].a1.value == 1, "ordered parameters");
}

void diagnosticDetails() {
    const auto result = compileSource(
        "program p; var total,a,b procedure foo(); begin write(0) end "
        "begin total:=1; a:=2; write(totel,1/(2-2),1/(2147483647+2147483647+2)) end"
    );
    const auto hasDetail = [&](std::string_view code, std::string_view text) {
        return std::ranges::any_of(result.diagnostics, [&](const Diagnostic& diagnostic) {
            return diagnostic.code == code && diagnostic.subject.find(text) != std::string::npos;
        });
    };
    check(hasDetail("S01", "'total'"), "missing spelling suggestion");
    check(std::ranges::count_if(result.diagnostics, [](const Diagnostic& diagnostic) {
        return diagnostic.code == "S07";
    }) == 2, "constant expression and wrapping zero divisor");
    check(hasDetail("S08", "a: written but never read"), "write-only variable");
    check(hasDetail("S08", "b: unused declaration"), "unused variable");
    check(hasDetail("S08", "foo: never called"), "uncalled procedure");
}

void errors() {
    const auto bad = compileSource("program p;\r\n{comment}\r\nbegin\r\n  @\r\nend");
    check(!bad.ok() && bad.diagnostics[0].code == "L01" &&
          bad.diagnostics[0].source.line == 4 && bad.diagnostics[0].source.column == 3, "CRLF location");
    const auto syntax = compileSource("program p; begin end");
    check(!syntax.ok() && syntax.diagnostics[0].code == "P01", "empty statement accepted");
    const auto semantic = compileSource("program p; const x:=1 begin x:=y; call x end");
    check(!semantic.ok(), "semantic errors accepted");
    for (const auto code : {"S01", "S03", "S04"}) {
        check(std::ranges::any_of(semantic.diagnostics, [&](const Diagnostic& diagnostic) {
            return diagnostic.code == code;
        }), code);
    }
}

}  // namespace

int main() {
    try {
        arithmetic();
        control();
        declarations();
        errors();
        diagnosticDetails();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
