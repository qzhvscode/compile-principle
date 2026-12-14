// C 优化模块的单元测试：基本块与流图、活跃变量、DAG 局部优化、全局清理、pass 管理器。
// 每个改写都交给 D 的后端和 VM 实际运行，检查 -O0 / -O1 / -O2 输出一致。
#include <cstdint>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/backend/module.hpp"
#include "../../src/opt/cfg.hpp"
#include "../../src/opt/liveness.hpp"
#include "../../src/opt/passes.hpp"
#include "../../src/vm/vm.hpp"
#include "check.hpp"
#include "pl0/opt.hpp"

namespace {
using namespace pl0;
using namespace pl0::opt;
using V = Operand;

Symbol make_symbol(SymId id, std::string name, SymKind kind, int level, int offset, SymId scope) {
  Symbol s;
  s.id = id;
  s.name = std::move(name);
  s.kind = kind;
  s.level = level;
  s.offset = offset;
  s.scope = scope;
  return s;
}
Symbol main_symbol(std::string name) {
  return make_symbol(0, std::move(name), SymKind::Proc, -1, 0, kNoSym);
}
Symbol variable(SymId id, std::string name, int level, int offset, SymId scope = 0) {
  return make_symbol(id, std::move(name), SymKind::Var, level, offset, scope);
}
Symbol procedure(SymId id, std::string name, int level, SymId scope = 0) {
  return make_symbol(id, std::move(name), SymKind::Proc, level, 0, scope);
}

std::vector<int> run(const Module& m, const std::string& input = {}) {
  const auto program = backend::compile_module(m);
  std::istringstream in(input);
  backend::VM machine(program, in);
  while (!machine.halted()) machine.step();
  return machine.output;
}

Module optimized(Module m, int level, std::vector<Remark>* remarks = nullptr) {
  optimize(m, level, remarks);
  return m;
}

std::string listing(const Module& m, std::size_t fn = 0) {
  std::string out;
  for (const Quad& q : m.functions.at(fn).code) {
    if (!out.empty()) out += "; ";
    out += quad_text(m, q);
  }
  return out;
}

bool has_remark(const std::vector<Remark>& remarks, RemarkKind kind, std::string_view pass,
                std::string_view text) {
  for (const Remark& r : remarks)
    if (r.kind == kind && r.pass == pass && r.message.find(text) != std::string::npos) return true;
  return false;
}

/// 三个优化级别的输出都等于 expected。
void check_all_levels(const Module& m, const std::string& input, const std::vector<int>& expected) {
  for (int level : {0, 1, 2}) {
    const auto output = run(optimized(m, level), input);
    if (output != expected) {
      std::ostringstream what;
      what << "-O" << level << " 输入 \"" << input << "\" 的输出与期望不符";
      ::check::fail(__FILE__, __LINE__, what.str());
    }
  }
}

// ---------- 四个 M0 手算样例（tests/cases/m0/*/expected-quads.md） ----------

Module arithmetic_sample() {
  Module m;
  m.symbols = {main_symbol("arithmetic"), variable(1, "x", 0, 3)};
  const auto c = V::constant;
  const auto s = V::sym;
  const auto t = V::temp;
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Assign, c(1), {}, s(1)},
                   {QOp::Mul, c(2), c(3), t(0)},
                   {QOp::Add, s(1), t(0), t(1)},
                   {QOp::Write, t(1)},
                   {QOp::Ret}}}};
  return m;
}

Module branch_loop_sample() {
  Module m;
  m.symbols = {main_symbol("branchloop"), variable(1, "x", 0, 3)};
  const auto c = V::constant;
  const auto s = V::sym;
  const auto t = V::temp;
  const auto j = V::quad_index;
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Assign, c(0), {}, s(1)},
                   {QOp::JLt, s(1), c(3), j(4)},
                   {QOp::Jmp, {}, {}, j(13)},
                   {QOp::Odd, s(1), {}, t(0)},
                   {QOp::Jz, t(0), {}, j(9)},
                   {QOp::Jmp, {}, {}, j(7)},
                   {QOp::Write, s(1)},
                   {QOp::Jmp, {}, {}, j(10)},
                   {QOp::Write, c(0)},
                   {QOp::Add, s(1), c(1), t(1)},
                   {QOp::Assign, t(1), {}, s(1)},
                   {QOp::Jmp, {}, {}, j(2)},
                   {QOp::Ret}}}};
  return m;
}

Module fact_sample() {
  Module m;
  m.symbols = {main_symbol("demo"),
               make_symbol(1, "max", SymKind::Const, 0, 0, 0),
               variable(2, "n", 0, 3),
               variable(3, "r", 0, 4),
               procedure(4, "fact", 0),
               make_symbol(5, "k", SymKind::Param, 1, 3, 4)};
  m.symbols[1].value = 10;
  m.symbols[4].params = {5};
  const auto c = V::constant;
  const auto s = V::sym;
  const auto t = V::temp;
  const auto j = V::quad_index;
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(2)},
                   {QOp::JGt, s(2), s(1), j(4)},
                   {QOp::Jmp, {}, {}, j(6)},
                   {QOp::Write, c(0)},
                   {QOp::Jmp, {}, {}, j(9)},
                   {QOp::Param, s(2)},
                   {QOp::Call, s(4), c(1)},
                   {QOp::Write, s(3)},
                   {QOp::Ret}}},
                 {4,
                  1,
                  {{QOp::Enter, s(4)},
                   {QOp::JLe, s(5), c(1), j(3)},
                   {QOp::Jmp, {}, {}, j(5)},
                   {QOp::Assign, c(1), {}, s(3)},
                   {QOp::Jmp, {}, {}, j(10)},
                   {QOp::Sub, s(5), c(1), t(0)},
                   {QOp::Param, t(0)},
                   {QOp::Call, s(4), c(1)},
                   {QOp::Mul, s(3), s(5), t(1)},
                   {QOp::Assign, t(1), {}, s(3)},
                   {QOp::Ret}}}};
  return m;
}

Module nested_call_sample() {
  Module m;
  m.symbols = {main_symbol("nestedcall"),
               variable(1, "sum", 0, 3),
               procedure(2, "outer", 0),
               make_symbol(3, "limit", SymKind::Param, 1, 3, 2),
               variable(4, "k", 1, 4, 2),
               procedure(5, "inner", 1, 2),
               make_symbol(6, "delta", SymKind::Param, 2, 3, 5)};
  m.symbols[2].params = {3};
  m.symbols[5].params = {6};
  const auto c = V::constant;
  const auto s = V::sym;
  const auto t = V::temp;
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Assign, c(1), {}, s(1)},
                   {QOp::Param, c(5)},
                   {QOp::Call, s(2), c(1)},
                   {QOp::Write, s(1)},
                   {QOp::Ret}}},
                 {2,
                  1,
                  {{QOp::Enter, s(2)},
                   {QOp::Assign, s(3), {}, s(4)},
                   {QOp::Param, s(4)},
                   {QOp::Call, s(5), c(1)},
                   {QOp::Ret}}},
                 {5,
                  2,
                  {{QOp::Enter, s(5)},
                   {QOp::Add, s(1), s(6), t(0)},
                   {QOp::Assign, t(0), {}, s(1)},
                   {QOp::Ret}}}};
  return m;
}

// 课件第 10 章 P284 的 DAG 原题，把 3.14 换成整数 3（PL/0 只有整数），R、r 由 read 读入，
// 末尾加两条 write 让 A、B 的结果可以观察。
Module courseware_dag_sample() {
  Module m;
  m.symbols = {main_symbol("dag"), variable(1, "R", 0, 3), variable(2, "r", 0, 4),
               variable(3, "A", 0, 5), variable(4, "B", 0, 6)};
  const auto c = V::constant;
  const auto s = V::sym;
  const auto t = V::temp;
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(1)},
                   {QOp::Read, {}, {}, s(2)},
                   {QOp::Assign, c(3), {}, t(0)},       // T0 := 3
                   {QOp::Mul, c(2), t(0), t(1)},        // T1 := 2 * T0
                   {QOp::Add, s(1), s(2), t(2)},        // T2 := R + r
                   {QOp::Mul, t(1), t(2), s(3)},        // A := T1 * T2
                   {QOp::Assign, s(3), {}, s(4)},       // B := A
                   {QOp::Mul, c(2), t(0), t(3)},        // T3 := 2 * T0
                   {QOp::Add, s(1), s(2), t(4)},        // T4 := R + r
                   {QOp::Mul, t(3), t(4), t(5)},        // T5 := T3 * T4
                   {QOp::Sub, s(1), s(2), t(6)},        // T6 := R - r
                   {QOp::Mul, t(5), t(6), s(4)},        // B := T5 * T6
                   {QOp::Write, s(3)},
                   {QOp::Write, s(4)},
                   {QOp::Ret}}}};
  return m;
}

// ---------- 基本块与流图 ----------

TEST_CASE("优化：基本块按三条入口规则划分，流图连边与课件算法一致") {
  const Module m = branch_loop_sample();
  const Function& f = m.functions[0];
  CHECK((find_leaders(f) == std::vector<std::size_t>{0, 2, 3, 4, 6, 7, 9, 10, 13}));
  const FlowGraph g = build_flow_graph(f);
  CHECK_EQ(dump_flow_graph(g),
           std::string("B0 [0, 2) -> B1\n"
                       "B1 [2, 3) -> B3 B2\n"
                       "B2 [3, 4) -> B8\n"
                       "B3 [4, 6) -> B6 B4\n"
                       "B4 [6, 7) -> B5\n"
                       "B5 [7, 9) -> B7\n"
                       "B6 [9, 10) -> B7\n"
                       "B7 [10, 13) -> B1\n"
                       "B8 [13, 14)\n"));
  CHECK((g.blocks[1].pred == std::vector<std::size_t>{0, 7}));
}

TEST_CASE("优化：无条件跳转之后、又不是跳转目标的语句不在任何基本块中") {
  Module m;
  m.symbols = {main_symbol("main")};
  const auto c = V::constant;
  m.functions = {{0,
                  0,
                  {{QOp::Write, c(1)},
                   {QOp::Jmp, {}, {}, V::quad_index(3)},
                   {QOp::Write, c(2)},
                   {QOp::Ret}}}};
  const FlowGraph g = build_flow_graph(m.functions[0]);
  CHECK_EQ(g.blocks.size(), std::size_t{2});
  CHECK(g.block_of[2] == kNoBlock);
  CHECK(run(m) == std::vector<int>{1});
  // -O1 删掉不可达的第 2 条；-O2 再把跳到下一条的 Jmp 删掉
  CHECK_EQ(listing(optimized(m, 1)), std::string("(write, 1, -, -); (j, -, -, (2)); (ret, -, -, -)"));
  CHECK_EQ(listing(optimized(m, 2)), std::string("(write, 1, -, -); (ret, -, -, -)"));
}

TEST_CASE("优化：Label 形式的跳转目标也能划分基本块") {
  Module m;
  m.symbols = {main_symbol("main"), variable(1, "n", 0, 3)};
  const auto c = V::constant;
  const auto s = V::sym;
  const auto head = V::label(80);
  const auto end = V::label(30);
  m.functions = {{0,
                  0,
                  {{QOp::Assign, c(3), {}, s(1)},
                   {QOp::Label, {}, {}, head},
                   {QOp::Jz, s(1), {}, end},
                   {QOp::Write, s(1)},
                   {QOp::Sub, s(1), c(1), s(1)},
                   {QOp::Jmp, {}, {}, head},
                   {QOp::Label, {}, {}, end},
                   {QOp::Ret}}}};
  const FlowGraph g = build_flow_graph(m.functions[0]);
  CHECK((find_leaders(m.functions[0]) == std::vector<std::size_t>{0, 1, 3, 6}));
  CHECK_EQ(g.blocks.size(), std::size_t{4});
  check_all_levels(m, "", {3, 2, 1});
}

// ---------- 活跃变量 ----------

TEST_CASE("优化：活跃变量——循环头入口 x 活跃，临时量不跨块，主程序结束时什么都不活跃") {
  const Module m = branch_loop_sample();
  const Function& f = m.functions[0];
  const FlowGraph g = build_flow_graph(f);
  const Liveness lv = live_variables(m, f, g);
  const Var x{false, 1};
  CHECK(lv.in[1].count(x));
  CHECK(!lv.in[1].count(Var{true, 0}));
  CHECK(lv.after[1].count(x));
  CHECK(lv.out[8].empty());
  CHECK_EQ(dump_set(m, lv.in[3]), std::string("{x}"));
}

TEST_CASE("优化：活跃变量——call 视为引用全部变量，ret 视为引用非本过程的变量") {
  const Module m = nested_call_sample();
  const UseDef call = use_def(m, m.functions[0], m.functions[0].code[3]);
  CHECK(call.use.count(Var{false, 1}));
  CHECK(call.use.count(Var{false, 4}));
  CHECK(!call.def);
  const UseDef ret = use_def(m, m.functions[2], m.functions[2].code[3]);
  CHECK(ret.use.count(Var{false, 1}));   // sum 属于主程序，inner 返回后还要用
  CHECK(!ret.use.count(Var{false, 6}));  // delta 是 inner 自己的形参
}

// ---------- DAG 局部优化 ----------

TEST_CASE("优化：课件第 10 章 P284 DAG 原题——附加标识符与课件图一致") {
  const Module m = courseware_dag_sample();
  CHECK_EQ(dump_dags(m, 0), std::string("B0 [0, 16)\n"
                                         "n0 = read R  {R}\n"
                                         "n1 = read r  {r}\n"
                                         "n2 = 3  {t0}\n"
                                         "n3 = 2  {}\n"
                                         "n4 = 6  {t1, t3}\n"
                                         "n5 = + n0 n1  {t2, t4}\n"
                                         "n6 = * n4 n5  {A, t5}\n"
                                         "n7 = - n0 n1  {t6}\n"
                                         "n8 = * n6 n7  {B}\n"));
}

TEST_CASE("优化：课件第 10 章 P284 DAG 原题——合并已知量、删除公共子表达式、删除无用赋值") {
  const Module m = courseware_dag_sample();
  std::vector<Remark> remarks;
  const Module o1 = optimized(m, 1, &remarks);
  // 与课件优化后的代码 S1:=R+r; A:=6.28*S1; S2:=R-r; B:=A*S2 一致
  CHECK_EQ(listing(o1), std::string("(enter, dag, -, -); (read, -, -, R); (read, -, -, r); "
                                    "(+, R, r, t2); (*, 6, t2, A); (-, R, r, t6); "
                                    "(*, A, t6, B); (write, A, -, -); (write, B, -, -); "
                                    "(ret, -, -, -)"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "local", "合并已知量：2 * 3 = 6"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "local", "删除公共子表达式：R + r"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "local", "直接用 A"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "dce", "删除无用赋值：B"));
  check_all_levels(m, "5 3", {48, 96});
  check_all_levels(m, "-7 2", {-30, 270});
}

TEST_CASE("优化：call 之后变量的已知值和公共子表达式都作废") {
  Module m;
  m.symbols = {main_symbol("main"), variable(1, "a", 0, 3), variable(2, "b", 0, 4),
               procedure(3, "p", 0), variable(4, "c", 0, 5)};
  const auto c = V::constant;
  const auto s = V::sym;
  const auto t = V::temp;
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(1)},
                   {QOp::Read, {}, {}, s(2)},
                   {QOp::Assign, c(7), {}, s(4)},
                   {QOp::Add, s(1), s(2), t(0)},
                   {QOp::Write, t(0)},
                   {QOp::Call, s(3), c(0)},
                   {QOp::Add, s(1), s(2), t(1)},
                   {QOp::Write, t(1)},
                   {QOp::Write, s(4)},
                   {QOp::Ret}}},
                 {3, 1, {{QOp::Enter, s(3)}, {QOp::Assign, c(10), {}, s(1)}, {QOp::Ret}}}};
  std::vector<Remark> remarks;
  const Module o1 = optimized(m, 1, &remarks);
  const auto& code = o1.functions[0].code;
  CHECK_EQ(quad_text(o1, code.at(code.size() - 4)), std::string("(+, a, b, t1)"));
  CHECK_EQ(quad_text(o1, code.at(code.size() - 2)), std::string("(write, c, -, -)"));
  CHECK(has_remark(remarks, RemarkKind::Missed, "local", "a + b 在第 4 条算过，但第 6 条 call"));
  CHECK(has_remark(remarks, RemarkKind::Missed, "local", "不能沿用它之前的已知值 7"));
  check_all_levels(m, "4 5", {9, 15, 7});
}

TEST_CASE("优化：嵌套过程能改调用者的局部量，call 之后不能用之前的常数") {
  Module m;
  m.symbols = {main_symbol("main"), procedure(1, "p", 0), variable(2, "x", 1, 3, 1),
               procedure(3, "q", 1, 1)};
  const auto c = V::constant;
  const auto s = V::sym;
  m.functions = {{0, 0, {{QOp::Enter, s(0)}, {QOp::Call, s(1), c(0)}, {QOp::Ret}}},
                 {1,
                  1,
                  {{QOp::Enter, s(1)},
                   {QOp::Assign, c(0), {}, s(2)},
                   {QOp::Call, s(3), c(0)},
                   {QOp::Write, s(2)},
                   {QOp::Ret}}},
                 {3, 2, {{QOp::Enter, s(3)}, {QOp::Assign, c(1), {}, s(2)}, {QOp::Ret}}}};
  check_all_levels(m, "", {1});
  CHECK_EQ(listing(optimized(m, 2), 1),
           std::string("(enter, p, -, -); (:=, 0, -, x); (call, q, 0, -); (write, x, -, -); "
                       "(ret, -, -, -)"));
}

TEST_CASE("优化：可能除零的除法不折叠、结果无用也不删") {
  Module m;
  m.symbols = {main_symbol("main"), variable(1, "x", 0, 3)};
  const auto c = V::constant;
  const auto s = V::sym;
  const auto t = V::temp;
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Assign, c(0), {}, s(1)},
                   {QOp::Div, c(5), s(1), t(0)},
                   {QOp::Write, c(1)},
                   {QOp::Ret}}}};
  for (int level : {0, 1, 2}) {
    std::vector<Remark> remarks;
    const Module o = optimized(m, level, &remarks);
    bool trapped = false;
    try {
      run(o);
    } catch (const std::runtime_error& e) {
      trapped = std::string(e.what()).find("E5000") != std::string::npos;
    }
    CHECK(trapped);
    if (level > 0) {
      CHECK(has_remark(remarks, RemarkKind::Missed, "local", "除数为 0"));
      CHECK(has_remark(remarks, RemarkKind::Missed, "dce", "除数可能为 0"));
    }
  }
}

TEST_CASE("优化：32 位常量运算——回绕、向零截断、INT_MIN / -1") {
  constexpr std::int32_t kMin = std::numeric_limits<std::int32_t>::min();
  constexpr std::int32_t kMax = std::numeric_limits<std::int32_t>::max();
  CHECK(fold(QOp::Add, kMax, 1) == kMin);
  CHECK(fold(QOp::Mul, 65536, 65536) == 0);
  CHECK(fold(QOp::Div, -7, 2) == -3);
  CHECK(fold(QOp::Mod, -7, 2) == -1);
  CHECK(fold(QOp::Div, kMin, -1) == kMin);
  CHECK(fold(QOp::Mod, kMin, -1) == 0);
  CHECK(fold(QOp::Neg, kMin, 0) == kMin);
  CHECK(fold(QOp::Odd, -3, 0) == 1);
  CHECK(!fold(QOp::Div, 1, 0));
  CHECK(!fold(QOp::Mod, 1, 0));
  CHECK(holds(QOp::Jz, 0, 0));
  CHECK(!holds(QOp::JGe, -1, 0));
}

TEST_CASE("优化：代数化简与复写传播") {
  Module m;
  m.symbols = {main_symbol("main"), variable(1, "x", 0, 3), variable(2, "y", 0, 4)};
  const auto c = V::constant;
  const auto s = V::sym;
  const auto t = V::temp;
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(1)},
                   {QOp::Mul, s(1), c(1), t(0)},  // x*1 = x
                   {QOp::Add, t(0), c(0), t(1)},  // t0+0 = t0 = x
                   {QOp::Sub, t(1), s(1), t(2)},  // x-x = 0
                   {QOp::Assign, t(1), {}, s(2)},
                   {QOp::Write, t(2)},
                   {QOp::Write, s(2)},
                   {QOp::Ret}}}};
  std::vector<Remark> remarks;
  CHECK_EQ(listing(optimized(m, 1, &remarks)),
           std::string("(enter, main, -, -); (read, -, -, x); (:=, x, -, y); "
                       "(write, 0, -, -); (write, y, -, -); (ret, -, -, -)"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "local", "代数化简：x * 1 = x"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "local", "复写传播"));
  check_all_levels(m, "-42", {0, -42});
}

TEST_CASE("优化：-O2 化简常量条件跳转并删除不可达代码") {
  Module m;
  m.symbols = {main_symbol("main"), variable(1, "x", 0, 3)};
  const auto c = V::constant;
  const auto s = V::sym;
  const auto j = V::quad_index;
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Assign, c(1), {}, s(1)},
                   {QOp::JGt, s(1), c(0), j(4)},
                   {QOp::Jmp, {}, {}, j(6)},
                   {QOp::Write, c(1)},
                   {QOp::Jmp, {}, {}, j(7)},
                   {QOp::Write, c(0)},
                   {QOp::Ret}}}};
  check_all_levels(m, "", {1});
  CHECK_EQ(optimized(m, 1).functions[0].code.size(), std::size_t{7});
  std::vector<Remark> remarks;
  Module o2 = m;
  const Stats stats = optimize(o2, 2, &remarks);
  CHECK_EQ(listing(o2), std::string("(enter, main, -, -); (write, 1, -, -); (ret, -, -, -)"));
  CHECK_EQ(stats.quads_before, std::size_t{8});
  CHECK_EQ(stats.quads_after, std::size_t{3});
  CHECK_EQ(stats.rounds, 3);
  CHECK(has_remark(remarks, RemarkKind::Applied, "branch", "条件 1 > 0 恒成立"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "dce", "不可到达"));
}

// ---------- 手算样例与 pass 管理器 ----------

TEST_CASE("优化：四个 M0 手算样例在 -O0/-O1/-O2 下输出一致") {
  check_all_levels(arithmetic_sample(), "", {7});
  check_all_levels(branch_loop_sample(), "", {0, 1, 0});
  for (const auto& [input, output] : std::vector<std::pair<std::string, int>>{
           {"3", 6}, {"0", 1}, {"1", 1}, {"11", 0}})
    check_all_levels(fact_sample(), input, {output});
  check_all_levels(nested_call_sample(), "", {6});

  CHECK_EQ(listing(optimized(arithmetic_sample(), 1)),
           std::string("(enter, arithmetic, -, -); (write, 7, -, -); (ret, -, -, -)"));
  // 跳到下一条的 Jmp（下标 6）只在 -O2 删除
  CHECK_EQ(optimized(branch_loop_sample(), 1).functions[0].code.size(), std::size_t{14});
  CHECK_EQ(optimized(branch_loop_sample(), 2).functions[0].code.size(), std::size_t{13});
  // inner 中 sum 是非局部变量，返回后主程序要用，不能删
  CHECK_EQ(listing(optimized(nested_call_sample(), 2), 2),
           std::string("(enter, inner, -, -); (+, sum, delta, t0); (:=, t0, -, sum); "
                       "(ret, -, -, -)"));
}

TEST_CASE("优化：pass 管理器——级别、pass 表、备注文本") {
  const auto all = passes();
  CHECK_EQ(all.size(), std::size_t{3});
  CHECK_EQ(all[0].name, std::string_view("local"));
  CHECK_EQ(all[1].level, 2);
  Module m = arithmetic_sample();
  const Stats none = optimize(m, 0);
  CHECK_EQ(none.rounds, 0);
  CHECK_EQ(none.quads_after, none.quads_before);
  bool rejected = false;
  try {
    optimize(m, 3);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  CHECK(rejected);
  std::vector<Remark> remarks;
  optimize(m, 1, &remarks);
  CHECK(!remarks.empty());
  CHECK_EQ(to_string(remarks.front()).rfind("[local] 已优化 过程 s0 第 ", 0), std::size_t{0});
}

}  // namespace
