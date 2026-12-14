// 循环优化单元测试：必经结点、自然循环、到达定值、代码外提三个条件。
// 课件第十章总结 S19（条件 1）、S21（条件 2）、S22（条件 3）的流图原样写成四元式：
// 先证明“强行外提就会算错”，再证明 licm 拒绝外提并说出违反了哪一条；每个拒绝都配一个能做的例子。
// 所有改写都交给 D 的后端和 VM 实际运行，比较 -O0 / -O1 / -O2 的输出。
#include <cstddef>
#include <cstdint>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "../../src/opt/cfg.hpp"
#include "../../src/opt/loops.hpp"
#include "../../src/opt/passes.hpp"
#include "../../src/opt/reaching.hpp"
#include "check.hpp"
#include "opt_fixture.hpp"

namespace {
using namespace opt_fixture;
using V = Operand;

const auto c = V::constant;
const auto s = V::sym;
const auto t = V::temp;
const auto j = V::quad_index;

// ---------- 课件流图用的符号：I、X、Y、J、A ----------

enum : SymId { kI = 1, kX, kY, kJ, kA };

Module textbook(std::vector<Quad> code) {
  Module m;
  m.symbols = {main_symbol("loop"),    variable(kI, "I", 0, 3), variable(kX, "X", 0, 4),
               variable(kY, "Y", 0, 5), variable(kJ, "J", 0, 6), variable(kA, "A", 0, 7)};
  m.functions = {{0, 0, std::move(code)}};
  return m;
}

// S19 条件 1：B3 的 I := 2 不是出口结点 B4 的必经结点，而 I 在循环后（B5 的 J := I）还要用。
//   B1: I := 1        B2: if X < Y goto B3      B3: I := 2; X := X + 1
//   B4: Y := Y - 1; if Y <= 20 goto B5（否则回 B2）  B5: J := I
// 本实现的块编号：B0 = 读入 + B1，B1 = B2 的条件跳转，B2 = B2 的 else 跳转，B3、B4 同课件，
// B5 = 回边 j，B6 = 课件 B5。
Module condition1() {
  return textbook({{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(kX)},
                   {QOp::Read, {}, {}, s(kY)},
                   {QOp::Assign, c(1), {}, s(kI)},   // 3  B1
                   {QOp::JLt, s(kX), s(kY), j(6)},   // 4  B2
                   {QOp::Jmp, {}, {}, j(8)},         // 5
                   {QOp::Assign, c(2), {}, s(kI)},   // 6  B3
                   {QOp::Add, s(kX), c(1), s(kX)},   // 7
                   {QOp::Sub, s(kY), c(1), s(kY)},   // 8  B4
                   {QOp::JLe, s(kY), c(20), j(11)},  // 9
                   {QOp::Jmp, {}, {}, j(4)},         // 10 回边
                   {QOp::Assign, s(kI), {}, s(kJ)},  // 11 B5
                   {QOp::Write, s(kJ)},
                   {QOp::Ret}});
}

// 课件 S19 右图：把 I := 2 强行提到前置结点 B2'。
Module condition1_forced() {
  return textbook({{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(kX)},
                   {QOp::Read, {}, {}, s(kY)},
                   {QOp::Assign, c(1), {}, s(kI)},
                   {QOp::Assign, c(2), {}, s(kI)},   // 4  B2'
                   {QOp::JLt, s(kX), s(kY), j(7)},
                   {QOp::Jmp, {}, {}, j(8)},
                   {QOp::Add, s(kX), c(1), s(kX)},
                   {QOp::Sub, s(kY), c(1), s(kY)},
                   {QOp::JLe, s(kY), c(20), j(11)},
                   {QOp::Jmp, {}, {}, j(5)},
                   {QOp::Assign, s(kI), {}, s(kJ)},
                   {QOp::Write, s(kJ)},
                   {QOp::Ret}});
}

// 课件 S20 的特例：I 在循环外不再被引用，循环中对 I 的引用只有 I := 2 能到达，
// 即使 B3 不是必经结点也能外提（条件②）。
Module condition1_special() {
  return textbook({{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(kX)},
                   {QOp::Read, {}, {}, s(kY)},
                   {QOp::Assign, c(1), {}, s(kI)},
                   {QOp::JLt, s(kX), s(kY), j(6)},
                   {QOp::Jmp, {}, {}, j(8)},
                   {QOp::Assign, c(2), {}, s(kI)},   // 6  B3
                   {QOp::Add, s(kX), s(kI), s(kX)},  // 7  X := X + I
                   {QOp::Sub, s(kY), c(1), s(kY)},
                   {QOp::JLe, s(kY), c(20), j(11)},
                   {QOp::Jmp, {}, {}, j(4)},
                   {QOp::Write, s(kX)},              // 11 循环后只用 X
                   {QOp::Ret}});
}

// S21 条件 2：B2 的 I := 3 是出口结点的必经结点，但 B3 里还有 I := 2。
Module condition2() {
  return textbook({{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(kX)},
                   {QOp::Read, {}, {}, s(kY)},
                   {QOp::Assign, c(1), {}, s(kI)},   // 3  B1
                   {QOp::Assign, c(3), {}, s(kI)},   // 4  B2
                   {QOp::JLt, s(kX), s(kY), j(7)},
                   {QOp::Jmp, {}, {}, j(9)},
                   {QOp::Assign, c(2), {}, s(kI)},   // 7  B3
                   {QOp::Add, s(kX), c(1), s(kX)},
                   {QOp::Sub, s(kY), c(1), s(kY)},   // 9  B4
                   {QOp::JLe, s(kY), c(20), j(12)},
                   {QOp::Jmp, {}, {}, j(4)},
                   {QOp::Assign, s(kI), {}, s(kJ)},  // 12 B5
                   {QOp::Write, s(kJ)},
                   {QOp::Ret}});
}

Module condition2_forced() {
  return textbook({{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(kX)},
                   {QOp::Read, {}, {}, s(kY)},
                   {QOp::Assign, c(1), {}, s(kI)},
                   {QOp::Assign, c(3), {}, s(kI)},   // 4  B2'
                   {QOp::JLt, s(kX), s(kY), j(7)},   // 5  B2
                   {QOp::Jmp, {}, {}, j(9)},
                   {QOp::Assign, c(2), {}, s(kI)},
                   {QOp::Add, s(kX), c(1), s(kX)},
                   {QOp::Sub, s(kY), c(1), s(kY)},
                   {QOp::JLe, s(kY), c(20), j(12)},
                   {QOp::Jmp, {}, {}, j(5)},         // 回边不再经过 I := 3
                   {QOp::Assign, s(kI), {}, s(kJ)},
                   {QOp::Write, s(kJ)},
                   {QOp::Ret}});
}

// S22 条件 3：B4 的 I := 2 是出口结点的必经结点，循环里也没有别的定值，
// 但 B3 的 A := I + 1 第一轮用的是循环前 I := 1 的值。
Module condition3() {
  return textbook({{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(kX)},
                   {QOp::Read, {}, {}, s(kY)},
                   {QOp::Assign, c(1), {}, s(kI)},   // 3  B1
                   {QOp::JLt, s(kX), s(kY), j(6)},   // 4  B2
                   {QOp::Jmp, {}, {}, j(8)},
                   {QOp::Add, s(kI), c(1), s(kA)},   // 6  B3
                   {QOp::Add, s(kX), c(1), s(kX)},
                   {QOp::Assign, c(2), {}, s(kI)},   // 8  B4
                   {QOp::Sub, s(kY), c(1), s(kY)},
                   {QOp::JLe, s(kY), c(0), j(12)},
                   {QOp::Jmp, {}, {}, j(4)},
                   {QOp::Assign, s(kA), {}, s(kJ)},  // 12 B5
                   {QOp::Write, s(kJ)},
                   {QOp::Ret}});
}

Module condition3_forced() {
  return textbook({{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(kX)},
                   {QOp::Read, {}, {}, s(kY)},
                   {QOp::Assign, c(1), {}, s(kI)},
                   {QOp::Assign, c(2), {}, s(kI)},   // 4  B2'
                   {QOp::JLt, s(kX), s(kY), j(7)},
                   {QOp::Jmp, {}, {}, j(9)},
                   {QOp::Add, s(kI), c(1), s(kA)},
                   {QOp::Add, s(kX), c(1), s(kX)},
                   {QOp::Sub, s(kY), c(1), s(kY)},
                   {QOp::JLe, s(kY), c(0), j(12)},
                   {QOp::Jmp, {}, {}, j(5)},
                   {QOp::Assign, s(kA), {}, s(kJ)},
                   {QOp::Write, s(kJ)},
                   {QOp::Ret}});
}

/// 只跑 licm 一个 pass，返回是否改动。
bool licm_only(Module& m, std::vector<Remark>& remarks) { return run_licm(m, remarks); }

std::size_t count_remarks(const std::vector<Remark>& remarks, RemarkKind kind,
                          std::string_view text) {
  std::size_t n = 0;
  for (const Remark& r : remarks)
    if (r.kind == kind && r.pass == "licm" && r.message.find(text) != std::string::npos) ++n;
  return n;
}

// ---------- 循环的查找 ----------

TEST_CASE("循环：课件 S19 流图的必经结点、回边、自然循环与到达定值") {
  const Module m = condition1();
  const Function& f = m.functions[0];
  const FlowGraph g = build_flow_graph(f);
  CHECK_EQ(dump_flow_graph(g), std::string("B0 [0, 4) -> B1\n"
                                           "B1 [4, 5) -> B3 B2\n"
                                           "B2 [5, 6) -> B4\n"
                                           "B3 [6, 8) -> B4\n"
                                           "B4 [8, 10) -> B6 B5\n"
                                           "B5 [10, 11) -> B1\n"
                                           "B6 [11, 14)\n"));
  const Dominators dom = dominators(g);
  CHECK_EQ(dump_dominators(dom), std::string("B0: {B0}\n"
                                             "B1: {B0, B1}\n"
                                             "B2: {B0, B1, B2}\n"
                                             "B3: {B0, B1, B3}\n"
                                             "B4: {B0, B1, B4}\n"
                                             "B5: {B0, B1, B4, B5}\n"
                                             "B6: {B0, B1, B4, B6}\n"));
  const auto edges = back_edges(g, dom);
  CHECK_EQ(edges.size(), std::size_t{1});
  CHECK_EQ(edges.at(0).from, std::size_t{5});
  CHECK_EQ(edges.at(0).to, std::size_t{1});
  // B3 不是出口结点 B4 的必经结点——条件 1 的反例就出在这里
  CHECK(!dom[4][3]);
  CHECK_EQ(dump_loops(natural_loops(g, dom)),
           std::string("入口 B1：{B1, B2, B3, B4, B5}，回边 B5→B1，出口 {B4}\n"));

  // 到达 J := I 的 I 的定值：B1 的 I := 1（第 3 条）和 B3 的 I := 2（第 6 条）
  const ReachingDefs rd = reaching_definitions(m, f, g);
  CHECK(rd.defs_of(11, Var{false, kI}) == std::vector<std::size_t>({3, 6}));
  // 循环入口处 X 的定值：read（第 1 条）和循环中的 X := X + 1（第 7 条）
  CHECK(rd.defs_of(4, Var{false, kX}) == std::vector<std::size_t>({1, 7}));
  // 第 0 条 enter 之前只有入口定值
  CHECK(rd.defs_of(0, Var{false, kY}) == std::vector<std::size_t>({kEntryDef}));
}

TEST_CASE("循环：同一入口的两条回边合并为一个循环，嵌套循环内层在前") {
  // 0 enter; 1 x := 0
  // 2 外层入口 j< x 9 → 4；3 j 15
  // 4 内层入口 j< x 5 → 6；5 j 13
  // 6 x := x + 1；7 jz x → 4（第二条回边）；8 j 4
  // 9..12 不可达的填充；13 x := x + 2；14 j 2；15 ret
  Module m;
  m.symbols = {main_symbol("nest"), variable(1, "x", 0, 3)};
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Assign, c(0), {}, s(1)},
                   {QOp::JLt, s(1), c(9), j(4)},
                   {QOp::Jmp, {}, {}, j(15)},
                   {QOp::JLt, s(1), c(5), j(6)},
                   {QOp::Jmp, {}, {}, j(13)},
                   {QOp::Add, s(1), c(1), s(1)},
                   {QOp::Jz, s(1), {}, j(4)},
                   {QOp::Jmp, {}, {}, j(4)},
                   {QOp::Write, c(-1)},
                   {QOp::Write, c(-1)},
                   {QOp::Write, c(-1)},
                   {QOp::Write, c(-1)},
                   {QOp::Add, s(1), c(2), s(1)},
                   {QOp::Jmp, {}, {}, j(2)},
                   {QOp::Ret}}}};
  const FlowGraph g = build_flow_graph(m.functions[0]);
  const auto loops = natural_loops(g, dominators(g));
  // 块：B1 [2] 外层入口，B2 [3] 出外层，B3 [4] 内层入口，B4 [5] 出内层，B5 [6, 8)，B6 [8]，
  // 第 9–12 条不在任何块中，B7 [13, 15)，B8 [15] ret
  CHECK_EQ(dump_loops(loops), std::string("入口 B3：{B3, B5, B6}，回边 B5→B3、B6→B3，出口 {B3}\n"
                                          "入口 B1：{B1, B3, B4, B5, B6, B7}，回边 B7→B1，出口 {B1}\n"));
}

// ---------- 课件三个反例：强行外提就算错；licm 拒绝并说明原因 ----------

TEST_CASE("代码外提：课件 S19 条件 1——不是出口必经结点且循环后仍要用，拒绝") {
  // 输入 X = 30、Y = 25：X < Y 一次都不成立，B3 从不执行，J 应该是 1
  CHECK(run(condition1(), "30 25") == std::vector<int>({1}));
  CHECK(run(condition1_forced(), "30 25") == std::vector<int>({2}));  // 强行外提：错

  Module m = condition1();
  std::vector<Remark> remarks;
  CHECK(!licm_only(m, remarks));
  CHECK_EQ(listing(m), listing(condition1()));
  CHECK(has_remark(remarks, RemarkKind::Missed, "licm",
                   "(:=, 2, -, I) 是循环（入口 B1）的不变运算，但不能外提：所在结点 B3 不是出口结点 "
                   "B4 的必经结点（条件①(i)），而且 I 离开循环后仍活跃（条件②）"));

  check_all_levels(condition1(), "30 25", {1});
  check_all_levels(condition1(), "1 25", {2});
  // 多轮运行时同一条“未优化”只报一次
  std::vector<Remark> o2;
  optimized(condition1(), 2, &o2);
  CHECK_EQ(count_remarks(o2, RemarkKind::Missed, "(:=, 2, -, I)"), std::size_t{1});
}

TEST_CASE("代码外提：课件 S20 特例——I 循环后不再用、引用只由它到达，按条件②外提") {
  Module m = condition1_special();
  std::vector<Remark> remarks;
  CHECK(licm_only(m, remarks));
  // I := 2 进入入口前的前置结点（第 4 条）；回边改跳新的入口第 5 条
  CHECK_EQ(listing(m), std::string("(enter, loop, -, -); (read, -, -, X); (read, -, -, Y); "
                                   "(:=, 1, -, I); (:=, 2, -, I); (j<, X, Y, (7)); (j, -, -, (8)); "
                                   "(+, X, I, X); (-, Y, 1, Y); (j<=, Y, 20, (11)); (j, -, -, (5)); "
                                   "(write, X, -, -); (ret, -, -, -)"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "licm", "满足条件②：I 离开循环后不再活跃"));
  for (const char* input : {"30 25", "1 25", "5 3"}) CHECK(run(m, input) == run(condition1_special(), input));
  check_all_levels(condition1_special(), "1 25", {11});
  check_all_levels(condition1_special(), "30 25", {30});
}

TEST_CASE("代码外提：课件 S21 条件 2——循环中还有别的定值，拒绝") {
  // X = 20、Y = 22：第一轮走 B3 把 I 改成 2，第二轮 I := 3 后不走 B3，J 应该是 3
  CHECK(run(condition2(), "20 22") == std::vector<int>({3}));
  CHECK(run(condition2_forced(), "20 22") == std::vector<int>({2}));  // 强行外提：错

  Module m = condition2();
  std::vector<Remark> remarks;
  CHECK(!licm_only(m, remarks));
  CHECK(has_remark(remarks, RemarkKind::Missed, "licm",
                   "(:=, 3, -, I) 是循环（入口 B1）的不变运算，但不能外提：I 在循环中第 7 条还有定值"
                   "（条件①(ii)）"));
  check_all_levels(condition2(), "20 22", {3});
  check_all_levels(condition2(), "19 22", {2});
}

TEST_CASE("代码外提：课件 S22 条件 3——引用还能由循环外的定值到达，拒绝") {
  // X = 0、Y = 1：只转一轮，A := I + 1 用的是 I := 1，J 应该是 2
  CHECK(run(condition3(), "0 1") == std::vector<int>({2}));
  CHECK(run(condition3_forced(), "0 1") == std::vector<int>({3}));  // 强行外提：错

  Module m = condition3();
  std::vector<Remark> remarks;
  CHECK(!licm_only(m, remarks));
  CHECK(has_remark(remarks, RemarkKind::Missed, "licm",
                   "(:=, 2, -, I) 是循环（入口 B1）的不变运算，但不能外提：循环中第 6 条引用的 I "
                   "还能由别的定值到达（条件①(iii)）"));
  check_all_levels(condition3(), "0 1", {2});
  check_all_levels(condition3(), "0 3", {3});
}

// ---------- 能做的外提 ----------

TEST_CASE("代码外提：while 条件里的 n * 2 在入口结点，按条件①外提") {
  // i := 0; while i < n * 2 do i := i + 1; write(i)
  Module m;
  m.symbols = {main_symbol("hdr"), variable(1, "i", 0, 3), variable(2, "n", 0, 4)};
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(2)},
                   {QOp::Assign, c(0), {}, s(1)},
                   {QOp::Mul, s(2), c(2), t(0)},  // 3  入口
                   {QOp::JLt, s(1), t(0), j(6)},
                   {QOp::Jmp, {}, {}, j(9)},
                   {QOp::Add, s(1), c(1), t(1)},
                   {QOp::Assign, t(1), {}, s(1)},
                   {QOp::Jmp, {}, {}, j(3)},
                   {QOp::Write, s(1)},
                   {QOp::Ret}}}};
  Module hoisted = m;
  std::vector<Remark> remarks;
  CHECK(licm_only(hoisted, remarks));
  // 乘法留在原位但成了前置结点；回边从第 3 条改到第 4 条，每轮不再算乘法
  CHECK_EQ(listing(hoisted), std::string("(enter, hdr, -, -); (read, -, -, n); (:=, 0, -, i); "
                                         "(*, n, 2, t0); (j<, i, t0, (6)); (j, -, -, (9)); "
                                         "(+, i, 1, t1); (:=, t1, -, i); (j, -, -, (4)); "
                                         "(write, i, -, -); (ret, -, -, -)"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "licm", "满足条件①：所在结点 B1 是全部出口结点的必经结点"));
  check_all_levels(m, "3", {6});
  check_all_levels(m, "0", {0});
}

TEST_CASE("代码外提：二重循环里的 a * b 先提出内层，再提出外层") {
  // s := 0; i := 0; while i < 3 do begin j := 0; while j < 4 do begin s := s + a * b; j := j + 1 end;
  // i := i + 1 end; write(s)
  Module m;
  m.symbols = {main_symbol("nest"), variable(1, "i", 0, 3), variable(2, "j", 0, 4),
               variable(3, "a", 0, 5),  variable(4, "b", 0, 6), variable(5, "s", 0, 7)};
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(3)},
                   {QOp::Read, {}, {}, s(4)},
                   {QOp::Assign, c(0), {}, s(5)},
                   {QOp::Assign, c(0), {}, s(1)},
                   {QOp::JLt, s(1), c(3), j(7)},  // 5  外层入口
                   {QOp::Jmp, {}, {}, j(19)},
                   {QOp::Assign, c(0), {}, s(2)},
                   {QOp::JLt, s(2), c(4), j(10)},  // 8  内层入口
                   {QOp::Jmp, {}, {}, j(16)},
                   {QOp::Mul, s(3), s(4), t(0)},  // 10
                   {QOp::Add, s(5), t(0), t(1)},
                   {QOp::Assign, t(1), {}, s(5)},
                   {QOp::Add, s(2), c(1), t(2)},
                   {QOp::Assign, t(2), {}, s(2)},
                   {QOp::Jmp, {}, {}, j(8)},
                   {QOp::Add, s(1), c(1), t(3)},
                   {QOp::Assign, t(3), {}, s(1)},
                   {QOp::Jmp, {}, {}, j(5)},
                   {QOp::Write, s(5)},
                   {QOp::Ret}}}};
  Module hoisted = m;
  std::vector<Remark> remarks;
  CHECK(licm_only(hoisted, remarks));
  CHECK_EQ(listing(hoisted),
           std::string("(enter, nest, -, -); (read, -, -, a); (read, -, -, b); (:=, 0, -, s); "
                       "(:=, 0, -, i); (*, a, b, t0); (j<, i, 3, (8)); (j, -, -, (19)); "
                       "(:=, 0, -, j); (j<, j, 4, (11)); (j, -, -, (16)); (+, s, t0, t1); "
                       "(:=, t1, -, s); (+, j, 1, t2); (:=, t2, -, j); (j, -, -, (9)); "
                       "(+, i, 1, t3); (:=, t3, -, i); (j, -, -, (6)); (write, s, -, -); "
                       "(ret, -, -, -)"));
  CHECK_EQ(count_remarks(remarks, RemarkKind::Applied, "(*, a, b, t0)"), std::size_t{2});
  check_all_levels(m, "2 5", {120});
  check_all_levels(m, "-3 7", {-252});
}

TEST_CASE("代码外提（扩展）：x := a * b 循环后还要用，只把乘法提出去存入新临时量") {
  // read(a, b, i); while i < 3 do begin x := a * b; i := i + 1 end; write(x)
  Module m;
  m.symbols = {main_symbol("split"), variable(1, "i", 0, 3), variable(2, "x", 0, 4),
               variable(3, "a", 0, 5), variable(4, "b", 0, 6)};
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(3)},
                   {QOp::Read, {}, {}, s(4)},
                   {QOp::Read, {}, {}, s(1)},
                   {QOp::JLt, s(1), c(3), j(6)},
                   {QOp::Jmp, {}, {}, j(10)},
                   {QOp::Mul, s(3), s(4), s(2)},  // 6  x := a * b
                   {QOp::Add, s(1), c(1), t(0)},
                   {QOp::Assign, t(0), {}, s(1)},
                   {QOp::Jmp, {}, {}, j(4)},
                   {QOp::Write, s(2)},
                   {QOp::Ret}}}};
  Module hoisted = m;
  std::vector<Remark> remarks;
  CHECK(licm_only(hoisted, remarks));
  CHECK_EQ(listing(hoisted), std::string("(enter, split, -, -); (read, -, -, a); (read, -, -, b); "
                                         "(read, -, -, i); (*, a, b, t1); (j<, i, 3, (7)); "
                                         "(j, -, -, (11)); (:=, t1, -, x); (+, i, 1, t0); "
                                         "(:=, t0, -, i); (j, -, -, (5)); (write, x, -, -); "
                                         "(ret, -, -, -)"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "licm", "原处改成 x := t1"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "licm", "条件①(i)"));
  // 循环一次都不执行时 x 保持 0；执行时是 a * b
  check_all_levels(m, "2 5 0", {10});
  check_all_levels(m, "2 5 7", {0});
}

// ---------- 必须拒绝的其他情况 ----------

TEST_CASE("代码外提：除数可能为 0 的除法不外提，循环不执行时不能凭空报错") {
  // read(d, n); i := 0; while i < n do begin x := 100 / d; i := i + 1 end; write(i)
  Module m;
  m.symbols = {main_symbol("div"), variable(1, "i", 0, 3), variable(2, "x", 0, 4),
               variable(3, "d", 0, 5), variable(4, "n", 0, 6)};
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Read, {}, {}, s(3)},
                   {QOp::Read, {}, {}, s(4)},
                   {QOp::Assign, c(0), {}, s(1)},
                   {QOp::JLt, s(1), s(4), j(6)},
                   {QOp::Jmp, {}, {}, j(10)},
                   {QOp::Div, c(100), s(3), s(2)},
                   {QOp::Add, s(1), c(1), t(0)},
                   {QOp::Assign, t(0), {}, s(1)},
                   {QOp::Jmp, {}, {}, j(4)},
                   {QOp::Write, s(1)},
                   {QOp::Ret}}}};
  Module hoisted = m;
  std::vector<Remark> remarks;
  CHECK(!licm_only(hoisted, remarks));
  CHECK(has_remark(remarks, RemarkKind::Missed, "licm", "除数可能为 0"));
  check_all_levels(m, "0 0", {0});  // 循环不执行：不能报错
  check_all_levels(m, "4 2", {2});
  for (int level : {0, 1, 2}) {
    bool trapped = false;
    try {
      run(optimized(m, level), "0 2");
    } catch (const std::runtime_error& e) {
      trapped = std::string(e.what()).find("E5000") != std::string::npos;
    }
    CHECK(trapped);
  }
}

// 主程序 s0；变量 i、x、a、s；过程 p 把 x 和 a 各加 1。
Module with_call(std::vector<Quad> body) {
  Module m;
  m.symbols = {main_symbol("calls"),     variable(1, "i", 0, 3), variable(2, "x", 0, 4),
               variable(3, "a", 0, 5),   variable(4, "s", 0, 6), procedure(5, "p", 0)};
  m.functions = {{0, 0, std::move(body)},
                 {5,
                  1,
                  {{QOp::Enter, s(5)},
                   {QOp::Add, s(2), c(1), s(2)},
                   {QOp::Add, s(3), c(1), s(3)},
                   {QOp::Ret}}}};
  return m;
}

TEST_CASE("代码外提：循环里的 call 可能改写变量——既不算不变运算，也不许外提对它的赋值") {
  // read(a); s := 0; i := 0; while i < 3 do begin x := 5; call p; s := s + x + a * 2; i := i + 1 end;
  // write(s)
  const Module m = with_call({{QOp::Enter, s(0)},
                              {QOp::Read, {}, {}, s(3)},
                              {QOp::Assign, c(0), {}, s(4)},
                              {QOp::Assign, c(0), {}, s(1)},
                              {QOp::JLt, s(1), c(3), j(6)},  // 4  入口
                              {QOp::Jmp, {}, {}, j(15)},
                              {QOp::Assign, c(5), {}, s(2)},  // 6  x := 5
                              {QOp::Call, s(5), c(0)},        // 7  call p
                              {QOp::Add, s(4), s(2), t(0)},
                              {QOp::Mul, s(3), c(2), t(1)},  // 9  a * 2
                              {QOp::Add, t(0), t(1), t(2)},
                              {QOp::Assign, t(2), {}, s(4)},
                              {QOp::Add, s(1), c(1), t(3)},
                              {QOp::Assign, t(3), {}, s(1)},
                              {QOp::Jmp, {}, {}, j(4)},
                              {QOp::Write, s(4)},
                              {QOp::Ret}});
  Module hoisted = m;
  std::vector<Remark> remarks;
  CHECK(!licm_only(hoisted, remarks));
  CHECK(has_remark(remarks, RemarkKind::Missed, "licm", "第 7 条 call 可能改写 x（条件①(ii)）"));
  CHECK_EQ(count_remarks(remarks, RemarkKind::Missed, "(*, a, 2, t1)"), std::size_t{0});  // 不是不变运算
  // a = 1：三轮 x 都是 6，a*2 依次是 4、6、8，s = 18 + 18 = 36
  check_all_levels(m, "1", {36});
}

// ---------- 随机结构化程序：三档输出（含运行时错误）必须一致 ----------

/// 一次运行的结果：输出，以及是否以运行时错误结束。
struct Outcome {
  std::vector<int> output;
  bool trapped = false;
  bool timeout = false;
  bool operator==(const Outcome&) const = default;
};

Outcome execute(const Module& m) {
  const auto program = backend::compile_module(m);
  std::istringstream in;
  backend::VM machine(program, in);
  Outcome o;
  try {
    for (int steps = 0; !machine.halted(); ++steps) {
      if (steps > 2'000'000) {
        o.timeout = true;
        break;
      }
      machine.step();
    }
  } catch (const std::runtime_error&) {
    o.trapped = true;
  }
  o.output = machine.output;
  return o;
}

// 像 B 的翻译器那样逐条生成四元式（跳转先占位再回填）。循环都是计数循环，保证终止；
// 计数器不在随机赋值的目标里，被调过程也改不到它。
class RandomProgram {
 public:
  explicit RandomProgram(unsigned seed) : rng_(seed) {}

  Module build() {
    enum : SymId { kP = 8, kL = 9, kK = 10 };
    Module m;
    m.symbols = {main_symbol("rnd"),     variable(1, "v0", 0, 3), variable(2, "v1", 0, 4),
                 variable(3, "v2", 0, 5), variable(4, "v3", 0, 6), variable(5, "v4", 0, 7),
                 variable(6, "c0", 0, 8), variable(7, "c1", 0, 9), procedure(kP, "p", 0),
                 variable(kL, "l", 1, 3, kP), variable(kK, "k", 1, 4, kP)};
    const std::vector<SymId> globals{1, 2, 3, 4, 5};

    // 过程 p：可以读写全局变量 v0–v4 和自己的局部量 l，计数器是 k，不再调用过程。
    std::vector<Quad> p{{QOp::Enter, s(kP)}};
    code_ = &p;
    next_temp_ = 0;
    readable_ = {1, 2, 3, kL};
    writable_ = {2, 3, kL};
    counters_ = {kK};
    allow_call_ = false;
    depth_ = 0;
    for (int n = 1 + pick(3); n-- > 0;) statement();
    p.push_back({QOp::Ret});

    // 主程序
    std::vector<Quad> top{{QOp::Enter, s(0)}};
    code_ = &top;
    next_temp_ = 0;
    readable_ = {1, 2, 3, 4, 5, 6};
    writable_ = globals;
    counters_ = {6, 7};
    allow_call_ = true;
    depth_ = 0;
    for (SymId v : globals) top.push_back({QOp::Assign, c(pick(13) - 3), {}, s(v)});
    for (int n = 3 + pick(4); n-- > 0;) statement();
    for (SymId v : globals) top.push_back({QOp::Write, s(v)});
    top.push_back({QOp::Ret});

    m.functions = {{0, 0, std::move(top)}, {kP, 1, std::move(p)}};
    return m;
  }

 private:
  int pick(int n) { return std::uniform_int_distribution<int>(0, n - 1)(rng_); }

  Operand fresh() { return t(next_temp_++); }
  std::size_t emit(Quad q) {
    code_->push_back(q);
    return code_->size() - 1;
  }
  void patch(std::size_t at) { (*code_)[at].res = j(static_cast<std::uint32_t>(code_->size())); }

  Operand expression(int depth) {
    const int k = pick(depth <= 0 ? 2 : 6);
    if (k == 0) return c(pick(15) - 4);
    if (k == 1) return s(readable_[pick(static_cast<int>(readable_.size()))]);
    if (k == 2) {
      const Operand a = expression(depth - 1);
      const Operand r = fresh();
      emit({QOp::Neg, a, {}, r});
      return r;
    }
    static constexpr QOp kOps[] = {QOp::Add, QOp::Sub, QOp::Mul, QOp::Div};
    const QOp op = kOps[pick(4)];
    const Operand a = expression(depth - 1);
    // 除数多数是非零常数，少数是任意表达式（可能为 0，检验运行时错误的时机不变）
    const Operand b = op == QOp::Div && pick(4) != 0 ? c(1 + pick(6)) : expression(depth - 1);
    const Operand r = fresh();
    emit({op, a, b, r});
    return r;
  }

  void assign() {
    const Operand value = expression(1 + pick(2));
    emit({QOp::Assign, value, {}, s(writable_[pick(static_cast<int>(writable_.size()))])});
  }

  // 条件为真跳到 then，否则跳到 else；返回待回填的“假出口”。
  std::size_t condition() {
    static constexpr QOp kRel[] = {QOp::JEq, QOp::JNe, QOp::JLt, QOp::JLe, QOp::JGt, QOp::JGe};
    const Operand a = expression(1);
    const Operand b = expression(1);
    const std::size_t truth = emit({kRel[pick(6)], a, b, {}});
    const std::size_t falsity = emit({QOp::Jmp});
    patch(truth);
    return falsity;
  }

  void statement() {
    const bool can_loop = depth_ < static_cast<int>(counters_.size());
    switch (pick(can_loop ? 7 : 5)) {
      case 0:
      case 1: assign(); break;
      case 2: emit({QOp::Write, expression(1)}); break;
      case 3:
        if (allow_call_)
          emit({QOp::Call, s(8), c(0)});
        else
          assign();
        break;
      case 4: {  // if … then … else …
        const std::size_t falsity = condition();
        ++depth_;
        statement();
        const std::size_t skip = emit({QOp::Jmp});
        patch(falsity);
        if (pick(2)) statement();
        --depth_;
        patch(skip);
        break;
      }
      default: {  // c := 0; while c < N do begin …; c := c + 1 end
        const SymId counter = counters_[static_cast<std::size_t>(depth_)];
        emit({QOp::Assign, c(0), {}, s(counter)});
        const std::size_t head = code_->size();
        const std::size_t truth = emit({QOp::JLt, s(counter), c(1 + pick(4)), {}});
        const std::size_t leave = emit({QOp::Jmp});
        patch(truth);
        ++depth_;
        for (int n = 1 + pick(3); n-- > 0;) statement();
        --depth_;
        const Operand bumped = fresh();
        emit({QOp::Add, s(counter), c(1), bumped});
        emit({QOp::Assign, bumped, {}, s(counter)});
        emit({QOp::Jmp, {}, {}, j(static_cast<std::uint32_t>(head))});
        patch(leave);
        break;
      }
    }
  }

  std::mt19937 rng_;
  std::vector<Quad>* code_ = nullptr;
  std::int64_t next_temp_ = 0;
  std::vector<SymId> readable_, writable_, counters_;
  bool allow_call_ = false;
  int depth_ = 0;
};

TEST_CASE("代码外提：400 个随机结构化程序在 -O0/-O1/-O2 下输出和运行时错误一致") {
  int hoisting_programs = 0;
  int trapping_programs = 0;
  for (unsigned seed = 1; seed <= 400; ++seed) {
    const Module m = RandomProgram(seed).build();
    const Outcome expected = execute(m);
    CHECK(!expected.timeout);
    trapping_programs += expected.trapped;
    for (int level : {1, 2}) {
      std::vector<Remark> remarks;
      const Module o = optimized(m, level, &remarks);
      Outcome got;
      try {
        got = execute(o);
      } catch (const std::exception& e) {
        ::check::fail(__FILE__, __LINE__,
                      "种子 " + std::to_string(seed) + " -O" + std::to_string(level) +
                          " 优化结果无法生成代码：" + e.what());
        continue;
      }
      if (!(got == expected)) {
        ::check::fail(__FILE__, __LINE__,
                      "种子 " + std::to_string(seed) + " -O" + std::to_string(level) +
                          " 与 -O0 不一致\n优化前：" + listing(m) + "\n优化后：" + listing(o));
      }
      if (level == 2 && has_remark(remarks, RemarkKind::Applied, "licm", "")) ++hoisting_programs;
    }
  }
  // 随机程序确实走到了外提和运行时错误这两条路，测试才有意义
  CHECK(hoisting_programs >= 100);
  CHECK(trapping_programs >= 10);
}

}  // namespace
