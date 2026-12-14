#include "pl0/pcode.hpp"
#include "pl0/source.hpp"

#include <array>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace pl0;

namespace {

void check(bool condition, const char* detail) {
    if (!condition) throw std::runtime_error(detail);
}

Code compile(std::string_view source) {
    const auto translation = compileSource(source);
    check(translation.ok(), "source rejected");
    return generatePcode(translation);
}

std::string run(const Code& code, const char* input, std::ostream* trace = nullptr) {
    std::istringstream in(input);
    std::ostringstream out;
    const auto error = execute(code, in, out, trace);
    if (error) throw std::runtime_error(error->message);
    return out.str();
}

void nested() {
    const auto code = compile(
        "program p; var n,sum "
        "procedure accumulate(k); procedure add(); begin sum:=sum+k end "
        "begin while k>0 do begin call add; k:=k-1 end end "
        "begin read(n); call accumulate(n); write(sum,n) end");
    std::ostringstream trace;
    check(run(code, "+3", &trace) == "6\n3\n", "nonlocal write or value parameter broken");
    check(run(code, "0") == "0\n0\n", "zero loop iterations broken");
    check(trace.str().find("L=2") != std::string::npos, "missing nonlocal access trace");

    std::array<bool, 10> seen{};
    for (const auto& instruction : code) seen.at(static_cast<std::size_t>(instruction.opcode)) = true;
    for (const auto covered : seen) check(covered, "missing course opcode");
}

void recursive() {
    const auto recursive = compile(
        "program p; var result "
        "procedure outer(); "
        "procedure rec(k); var local "
        "begin if k>0 then begin call rec(k-1); local:=k end; result:=result+local end "
        "begin call rec(4) end "
        "begin call outer; call outer; write(result) end");
    std::ostringstream trace;
    check(run(recursive, "", &trace) == "20\n", "recursive frame or local initialization broken");
    check(trace.str().find("SL=4 DL=7") != std::string::npos, "recursive call must preserve the lexical parent");

    const auto sibling = compile(
        "program p; var s "
        "procedure a(y); begin s:=s+y end;"
        "procedure b(x); begin call a(x); call a(2*x) end "
        "begin call b(5); write(s) end");
    check(run(sibling, "") == "15\n", "sibling call or argument order broken");
}

void arithmetic() {
    const auto code = compile(
        "program p; begin write(1+2*3,-5/2,2147483647+1,(2147483647+1)/(-1)); "
        "if odd (-3) then write(9) else write(0) end");
    check(run(code, "") == "7\n-2\n-2147483648\n-2147483648\n9\n", "VM arithmetic rules");
}

void faults() {
    std::istringstream in("9bad");
    std::ostringstream out;
    const auto divide = execute(compile("program p;\nbegin write(1/0) end"), in, out);
    check(divide && divide->source.line == 2 && divide->source.column == 14 &&
          std::string_view(divide->message) == "division by zero", "missing mapped division fault");
    const auto badInput = execute(compile("program p; var x begin read(x) end"), in, out);
    check(badInput && std::string_view(badInput->message) == "invalid integer input", "invalid input accepted");
    const auto loop = execute(compile("program p; var x begin while 1=1 do x:=1 end"), in, out,
                              nullptr, {30, 128});
    check(loop && std::string_view(loop->message) == "execution step limit exceeded", "missing loop limit");
    const auto stack = execute(compile(
        "program p; procedure rec(); begin call rec end begin call rec end"), in, out, nullptr, {1000, 20});
    check(stack && std::string_view(stack->message) == "stack capacity exceeded", "missing stack limit");
}

}  // namespace

int main() {
    try {
        nested();
        recursive();
        arithmetic();
        faults();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
