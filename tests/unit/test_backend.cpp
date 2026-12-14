#include <algorithm>
#include <sstream>

#include "../../src/backend/backend.hpp"
#include "../../src/backend/module.hpp"
#include "../../src/vm/vm.hpp"
#include "check.hpp"

namespace {
using namespace pl0;
using namespace pl0::backend;
using V = Operand;

std::vector<int> execute(const Program& program, bool display = false) {
  std::istringstream input;
  VMOptions options;
  options.display = display;
  VM machine(program, input, options);
  while (!machine.halted()) machine.step();
  return machine.output;
}

TEST_CASE("后端接收公共 Module，选指与 VM 直接使用公共 Op / Instr") {
  Module m;
  m.functions.push_back({0,
                         0,
                         {{QOp::Mul, V::constant(2), V::constant(3), V::temp(0), 7},
                          {QOp::Add, V::constant(1), V::temp(0), V::temp(1), 8},
                          {QOp::Write, V::temp(1), {}, {}, 9},
                          {QOp::Ret}}});
  ModuleLayout layout;
  layout.sources[7].begin.line = 10;
  layout.sources[8].begin.line = 11;
  layout.sources[9].begin.line = 12;
  for (bool optimize : {false, true}) {
    const auto pg = compile_module(m, layout, optimize);
    CHECK(execute(pg) == std::vector<int>{7});
    std::stringstream saved;
    write_code(pg, saved);
    const auto reloaded = read_code(saved);
    for (size_t i = 0; i < pg.code.size(); ++i) CHECK_EQ(pg.code[i].prov, reloaded.code.at(i).prov);
    CHECK(std::any_of(pg.code.begin(), pg.code.end(), [](const Instruction& x) {
      const Instr& ins = x;
      return ins.f == Op::OPR && ins.a == static_cast<int>(Opr::Mul) && x.prov == 7 && x.line == 10;
    }));
  }
}
TEST_CASE("公共标号、Jz、Nop 和回边：循环累加") {
  const auto n = V::temp(1), sum = V::temp(2), head = V::label(80), end = V::label(30);
  Module m;
  m.functions.push_back({0,
                         0,
                         {{QOp::Assign, V::constant(3), {}, n},
                          {QOp::Assign, V::constant(0), {}, sum},
                          {QOp::Label, {}, {}, head},
                          {QOp::Nop},
                          {QOp::Jz, n, {}, end},
                          {QOp::Add, sum, n, sum},
                          {QOp::Sub, n, V::constant(1), n},
                          {QOp::Jmp, {}, {}, head},
                          {QOp::Label, {}, {}, end},
                          {QOp::Write, sum},
                          {QOp::Ret}}});
  for (bool opt : {false, true}) CHECK(execute(compile_module(m, {}, opt)) == std::vector<int>{6});
  m.functions.front().code[4].res = V::label(123);
  bool rejected = false;
  try {
    compile_module(m);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  CHECK(rejected);
}

TEST_CASE("直接执行 B 原型导出的带地址和源位置的 P-code") {
  std::istringstream input("0 INT 0,3  2:1\n1 LIT 0,7  3:9\n2 WRT 0,0  3:3\n3 OPR 0,0  4:1\n");
  const auto program = read_code(input);
  CHECK(execute(program) == std::vector<int>{7});
  CHECK_EQ(program.code.at(1).line, 3);
  CHECK_EQ(program.code.at(1).quad, -1);
  for (const char* invalid : {"1 INT 0,3  2:1", "0 INT 0,3  2:x", "0 INT 0,3  2"}) {
    std::istringstream broken(invalid);
    bool rejected = false;
    try {
      read_code(broken);
    } catch (const std::runtime_error&) {
      rejected = true;
    }
    CHECK(rejected);
  }
}
Symbol named(SymId id, std::string name, SymKind kind, int level, int offset = 0) {
  Symbol s;
  s.id = id;
  s.name = std::move(name);
  s.kind = kind;
  s.level = level;
  s.offset = offset;
  return s;
}
TEST_CASE("公共符号与三层作用域：保留变量偏移、值参和同层不同帧") {
  Module m;
  m.symbols = {named(0, "program", SymKind::Proc, 0), named(1, "x", SymKind::Var, 0, 5),
               named(2, "outer", SymKind::Proc, 0),   named(3, "k", SymKind::Param, 1, 3),
               named(4, "inner", SymKind::Proc, 1),   named(5, "sibling", SymKind::Proc, 0),
               named(6, "x", SymKind::Var, 1, 4),     named(7, "x", SymKind::Var, 1, 4)};
  m.symbols[2].params = {3};
  m.symbols[2].frame_size = 6;
  const auto c = V::constant;
  const auto s = V::sym;
  m.functions = {{0,
                  0,
                  {{QOp::Assign, c(10), {}, s(1)},
                   {QOp::Param, c(3)},
                   {QOp::Call, s(2), c(1)},
                   {QOp::Call, s(5), c(0)},
                   {QOp::Write, s(1)},
                   {QOp::Ret}}},
                 {2,
                  1,
                  {{QOp::Enter, s(2)},
                   {QOp::Assign, c(5), {}, s(6)},
                   {QOp::Call, s(4), c(0)},
                   {QOp::Write, s(6)},
                   {QOp::Ret}}},
                 {4, 2, {{QOp::Add, s(1), s(3), s(1)}, {QOp::Add, s(6), s(3), s(6)}, {QOp::Ret}}},
                 {5, 1, {{QOp::Write, s(7)}, {QOp::Ret}}}};
  ModuleLayout layout;
  layout.owners = {{4, 2}, {6, 2}, {7, 5}};
  const auto pg = compile_module(m, layout);
  for (bool display : {false, true}) CHECK((execute(pg, display) == std::vector<int>{8, 0, 13}));
  CHECK(std::any_of(pg.code.begin(), pg.code.end(),
                    [](const Instruction& i) { return i.f == Op::STO && i.l == 2 && i.a == 5; }));
  layout.owners.erase(7);
  bool rejected = false;
  try {
    compile_module(m, layout);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  CHECK(rejected);
}
}  // namespace
