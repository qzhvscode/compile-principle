/*
 * 程序名：test_iv.cpp
 * 所属模块：代码优化——单元测试（C 负责）
 * 功能：强度削弱与删除归纳变量的单元测试。课件例 10.9 的流图（去掉数组，改成输出 T3、T7）
 *       原样写成四元式，检查削弱后的四元式和备注；再给出课件例 10.10 的 R := 100 + T1
 *       在 32 位回绕下真的会算错的输入，证明拒绝是必要的。每个“能做”配一个“必须拒绝”；
 *       最后用 500 个随机计数循环程序比较 -O0 / -O1 / -O2 的输出。
 * 对应课件：第 10 章 10.3.2 强度削弱、10.3.3 删除归纳变量；第十章总结 S25–S33，例 10.9、10.10
 * 主要内容：课件流图的四元式；IvProgram 随机计数循环生成器；各个 TEST_CASE
 * 输入：无
 * 输出：测试结果（失败时打印出错的位置和原因）
 * 作者：刘通良（C）    日期：2026-12-14
 */
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

#include "../../src/opt/passes.hpp"
#include "check.hpp"
#include "opt_fixture.hpp"

namespace {
using namespace opt_fixture;


// 主程序 iv，变量依次是 names（SymId 从 1 起）。
Module program(const std::vector<std::string>& names, std::vector<Quad> code) {
  Module m;
  m.symbols = {main_symbol("iv")};
  for (std::size_t k = 0; k < names.size(); ++k)
    m.symbols.push_back(variable((SymId)(k + 1), names[k], 0, (int)(3 + k)));
  m.functions = {{0, 0, code}};
  return m;
}

// 只跑 iv 一个 pass，返回是否改动。
bool iv_only(Module& m, std::vector<Remark>& remarks) { return run_iv(m, remarks); }

std::size_t count_remarks(const std::vector<Remark>& remarks, RemarkKind kind,
                          const std::string& text) {
  std::size_t n = 0;
  for (const Remark& r : remarks)
    if (r.kind == kind && r.pass == "iv" && r.message.find(text) != std::string::npos) ++n;
  return n;
}

// ---------- 课件例 10.9、10.10 ----------

const SymId kI = 1;
const SymId kJ = 2;

// 课件 S28 左图：代码外提之后的流图。T1 := 2 * J、T5 := 2 * J 已在前置结点 B2'；
// 数组运算 T9 := T8[T7]、T4[T3] := T9 + 1 换成输出 T3、T7（同样是在 I := I + 1 之前引用）。
Module example_10_9() {
  return program({"I", "J"}, {{QOp::Enter, s(0)},
                              {QOp::Read, {}, {}, s(kJ)},
                              {QOp::Assign, c(1), {}, s(kI)},  // 2  (1) B1
                              {QOp::Mul, c(2), s(kJ), t(1)},   // 3  (3) B2'
                              {QOp::Mul, c(2), s(kJ), t(5)},   // 4  (7)
                              {QOp::JGt, s(kI), c(10), j(14)}, // 5  (2) B2
                              {QOp::Mul, c(10), s(kI), t(2)},  // 6  (4) B3
                              {QOp::Add, t(2), t(1), t(3)},    // 7  (5)
                              {QOp::Mul, c(10), s(kI), t(6)},  // 8  (8)
                              {QOp::Add, t(6), t(5), t(7)},    // 9  (9)
                              {QOp::Write, t(3)},              // 10 代替 T4[T3] := …
                              {QOp::Write, t(7)},              // 11 代替 T9 := T8[T7]
                              {QOp::Add, s(kI), c(1), s(kI)},  // 12 (13)
                              {QOp::Jmp, {}, {}, j(5)},        // 13 (14)
                              {QOp::Ret}});                    // 14 (15)
}

// 课件 S31 右图：强度削弱并用 T3 > R（R := 100 + T1）删除 I 之后的流图，照抄。
Module example_10_10_courseware() {
  return program({"I", "J"}, {{QOp::Enter, s(0)},
                              {QOp::Read, {}, {}, s(kJ)},
                              {QOp::Assign, c(1), {}, s(kI)},
                              {QOp::Mul, c(2), s(kJ), t(1)},
                              {QOp::Mul, c(2), s(kJ), t(5)},
                              {QOp::Mul, c(10), s(kI), t(2)},  // (4)
                              {QOp::Mul, c(10), s(kI), t(6)},  // (8)
                              {QOp::Add, t(2), t(1), t(3)},    // (5)
                              {QOp::Add, t(6), t(5), t(7)},    // (9)
                              {QOp::Add, c(100), t(1), t(8)},  // (21) R := 100 + T1
                              {QOp::JGt, t(3), t(8), j(16)},   // 10 (22) if T3 > R goto (15)
                              {QOp::Write, t(3)},
                              {QOp::Write, t(7)},
                              {QOp::Add, t(3), c(10), t(3)},   // (5')
                              {QOp::Add, t(7), c(10), t(7)},   // (9')
                              {QOp::Jmp, {}, {}, j(10)},
                              {QOp::Ret}});
}

std::vector<int> example_output(std::int64_t j_value) {
  std::vector<int> out;
  for (std::int64_t i = 1; i <= 10; ++i) {
    const int v = wrap32(10 * i + wrap32(2 * j_value));
    out.push_back(v);
    out.push_back(v);
  }
  return out;
}

TEST_CASE("强度削弱：课件例 10.9——乘法改加法，加法提到循环外，T2、T6 只被削弱掉的加法引用") {
  Module m = example_10_9();
  std::vector<Remark> remarks;
  CHECK(iv_only(m, remarks));
  // 前置结点算 T2、T3、T6、T7 的初值；循环中 I 的递归赋值删掉，只剩 T2、T3、T7 的递推。
  // 控制条件用 T2 > 100 而不是课件的 T3 > R：T1 的值未知，T3 可能溢出（见下一个用例）。
  CHECK_EQ(listing(m),
           std::string("(enter, iv, -, -); (read, -, -, J); (:=, 1, -, I); (*, 2, J, t1); "
                       "(*, 2, J, t5); (*, 10, I, t2); (+, t2, t1, t3); (*, 10, I, t6); "
                       "(+, t6, t5, t7); (j>, t2, 100, (16)); (write, t3, -, -); "
                       "(write, t7, -, -); (+, t2, 10, t2); (+, t3, 10, t3); (+, t7, 10, t7); "
                       "(j, -, -, (9)); (ret, -, -, -)"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv",
                   "强度削弱：(*, 10, I, t2) 中 t2 与基本归纳变量 I 同族（t2 = 10 * I）"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv",
                   "强度削弱（加法）：(+, t2, t1, t3) 中 t3 与基本归纳变量 I 同族（t3 = 10 * I + t1）"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv",
                   "削弱后循环中不再有人引用 t6，不生成递推赋值"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv",
                   "删除归纳变量：控制条件 I > 10 改用同族归纳变量 t2 = 10 * I，写成 t2 > 100"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv", "在这条控制条件上取值 1…11"));
  for (std::int64_t j_value : {3, 1073741799, -1073741800})
    check_all_levels(example_10_9(), std::to_string(j_value), example_output(j_value));
}

TEST_CASE("删除归纳变量：课件例 10.10 的 T3 > R（R := 100 + T1）在 32 位回绕下会算错") {
  // J = 3 时课件的改写与原程序一致
  CHECK(run(example_10_10_courseware(), "3") == example_output(3));
  // J = 1073741799 时 T1 = 2147483598，R = 100 + T1 回绕成 -2147483598，T3 = 10 + T1 > R，
  // 循环一次都不执行；原程序 I 从 1 到 10 照常输出 20 个数
  CHECK(run(example_10_10_courseware(), "1073741799").empty());
  CHECK_EQ(run(example_10_9(), "1073741799").size(), std::size_t{20});
  // 本实现不用含未知量 T1 的 T3、T7 改写控制条件，-O2 照样输出 20 个数（上一个用例的 check_all_levels）
  Module m = example_10_9();
  std::vector<Remark> remarks;
  CHECK(iv_only(m, remarks));
  CHECK(listing(m).find("(j>, t2, 100,") != std::string::npos);
  CHECK(listing(m).find("(j>, t3,") == std::string::npos);
}

// ---------- 能做：B 的翻译风格 ----------

// i := 1; s := 0; while i <= 10 do begin x := i * 3; s := s + x + 2 * i; i := i + 1 end; write(s)
Module triple_sum() {
  return program({"i", "x", "s"}, {{QOp::Enter, s(0)},
                                   {QOp::Assign, c(1), {}, s(1)},
                                   {QOp::Assign, c(0), {}, s(3)},
                                   {QOp::JLe, s(1), c(10), j(5)},  // 3  入口
                                   {QOp::Jmp, {}, {}, j(14)},
                                   {QOp::Mul, s(1), c(3), t(0)},  // 5
                                   {QOp::Assign, t(0), {}, s(2)},
                                   {QOp::Add, s(3), s(2), t(1)},
                                   {QOp::Mul, c(2), s(1), t(2)},  // 8
                                   {QOp::Add, t(1), t(2), t(3)},
                                   {QOp::Assign, t(3), {}, s(3)},
                                   {QOp::Add, s(1), c(1), t(4)},  // 11
                                   {QOp::Assign, t(4), {}, s(1)},  // 12
                                   {QOp::Jmp, {}, {}, j(3)},
                                   {QOp::Write, s(3)},
                                   {QOp::Ret}});
}

TEST_CASE("删除归纳变量：i <= 10 改成 t0 <= 30，i 的两条递归赋值删除，-O2 完整流水线") {
  std::vector<Remark> remarks;
  const Module o = optimized(triple_sum(), 2, &remarks);
  // 前置结点的 t0 := i * 3、t2 := 2 * i 被 local 合并成常数，i := 1 随后成了无用赋值
  CHECK_EQ(listing(o), std::string("(enter, iv, -, -); (:=, 0, -, s); (:=, 3, -, t0); "
                                   "(:=, 2, -, t2); (j<=, t0, 30, (6)); (j, -, -, (13)); "
                                   "(:=, t0, -, x); (+, s, x, t1); (+, t1, t2, t3); "
                                   "(:=, t3, -, s); (+, x, 3, t0); (+, t2, 2, t2); "
                                   "(j, -, -, (4)); (write, s, -, -); (ret, -, -, -)"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv", "写成 t0 <= 30"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv", "删除第 11、12 条"));
  CHECK_EQ(count_remarks(remarks, RemarkKind::Applied, "强度削弱："), std::size_t{2});
  check_all_levels(triple_sum(), "", {275});
}

// i := 0; s := 0; while i < 5 do begin x := i * 4; s := s + x; i := i + 1 end; write(s); write(after)
Module quad_sum(SymId written_after) {
  return program({"i", "x", "s"}, {{QOp::Enter, s(0)},
                                   {QOp::Assign, c(0), {}, s(1)},
                                   {QOp::Assign, c(0), {}, s(3)},
                                   {QOp::JLt, s(1), c(5), j(5)},  // 3  入口
                                   {QOp::Jmp, {}, {}, j(11)},
                                   {QOp::Mul, s(1), c(4), s(2)},  // 5  x := i * 4
                                   {QOp::Add, s(3), s(2), t(0)},
                                   {QOp::Assign, t(0), {}, s(3)},
                                   {QOp::Add, s(1), c(1), t(1)},
                                   {QOp::Assign, t(1), {}, s(1)},
                                   {QOp::Jmp, {}, {}, j(3)},
                                   {QOp::Write, s(3)},
                                   {QOp::Write, s(written_after)},
                                   {QOp::Ret}});
}

TEST_CASE("强度削弱：x 循环后还要用——新开临时量递推，原处改成 x := t2，再用 t2 删除 i") {
  Module m = quad_sum(2);
  std::vector<Remark> remarks;
  CHECK(iv_only(m, remarks));
  CHECK_EQ(listing(m), std::string("(enter, iv, -, -); (:=, 0, -, i); (:=, 0, -, s); "
                                   "(*, i, 4, t2); (j<, t2, 20, (6)); (j, -, -, (11)); "
                                   "(:=, t2, -, x); (+, s, x, t0); (:=, t0, -, s); "
                                   "(+, t2, 4, t2); (j, -, -, (4)); (write, s, -, -); "
                                   "(write, x, -, -); (ret, -, -, -)"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv",
                   "x 离开循环后仍活跃，不能让 x 自己递推，新开临时量 t2 递推，原处改成 x := t2"));
  check_all_levels(quad_sum(2), "", {40, 16});
}

// ---------- 必须拒绝 ----------

TEST_CASE("删除归纳变量：i 离开循环后仍活跃，只削弱不删除") {
  Module m = quad_sum(1);
  std::vector<Remark> remarks;
  CHECK(iv_only(m, remarks));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv", "强度削弱：(*, i, 4, x)"));
  CHECK(has_remark(remarks, RemarkKind::Missed, "iv", "不删除归纳变量 i（控制条件 i < 5）：i 离开循环后仍活跃"));
  CHECK(listing(m).find("(j<, i, 5,") != std::string::npos);
  check_all_levels(quad_sum(1), "", {40, 5});
}

TEST_CASE("删除归纳变量：上界 n 是读入的，无法证明 4 * n 不溢出") {
  // read(n); i := 0; s := 0; while i < n do begin t0 := i * 4; s := s + t0; i := i + 1 end; write(s)
  const Module m = program({"i", "n", "s"}, {{QOp::Enter, s(0)},
                                            {QOp::Read, {}, {}, s(2)},
                                            {QOp::Assign, c(0), {}, s(1)},
                                            {QOp::Assign, c(0), {}, s(3)},
                                            {QOp::JLt, s(1), s(2), j(6)},
                                            {QOp::Jmp, {}, {}, j(12)},
                                            {QOp::Mul, s(1), c(4), t(0)},
                                            {QOp::Add, s(3), t(0), t(1)},
                                            {QOp::Assign, t(1), {}, s(3)},
                                            {QOp::Add, s(1), c(1), t(2)},
                                            {QOp::Assign, t(2), {}, s(1)},
                                            {QOp::Jmp, {}, {}, j(4)},
                                            {QOp::Write, s(3)},
                                            {QOp::Ret}});
  Module o = m;
  std::vector<Remark> remarks;
  CHECK(iv_only(o, remarks));
  CHECK(has_remark(remarks, RemarkKind::Missed, "iv",
                   "不删除归纳变量 i：控制条件中的 n 不是常数，无法证明换成同族归纳变量后不溢出"));
  check_all_levels(m, "5", {40});
  check_all_levels(m, "0", {0});
}

TEST_CASE("删除归纳变量：i 从 2147483000 起，2 * i 超出 32 位，比较大小会变，拒绝") {
  // i := 2147483000; s := 0; while i < 2147483640 do begin t0 := i * 2; s := s + t0; i := i + 1 end
  const Module m = program({"i", "s"}, {{QOp::Enter, s(0)},
                                       {QOp::Assign, c(2147483000), {}, s(1)},
                                       {QOp::Assign, c(0), {}, s(2)},
                                       {QOp::JLt, s(1), c(2147483640), j(5)},
                                       {QOp::Jmp, {}, {}, j(11)},
                                       {QOp::Mul, s(1), c(2), t(0)},
                                       {QOp::Add, s(2), t(0), t(1)},
                                       {QOp::Assign, t(1), {}, s(2)},
                                       {QOp::Add, s(1), c(1), t(2)},
                                       {QOp::Assign, t(2), {}, s(1)},
                                       {QOp::Jmp, {}, {}, j(3)},
                                       {QOp::Write, s(2)},
                                       {QOp::Ret}});
  Module o = m;
  std::vector<Remark> remarks;
  CHECK(iv_only(o, remarks));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv", "强度削弱：(*, i, 2, t0)"));
  CHECK(has_remark(remarks, RemarkKind::Missed, "iv",
                   "取值 2147483000…2147483640，t0 = 2 * i 在 i = 2147483000 时超出 32 位"));
  check_all_levels(m, "", {-420480});  // 强度削弱在回绕下仍然正确
}

// read(i); while i <> 100 do begin t0 := i * k; write(t0); i := i + 1 end
Module until_hundred(std::int32_t k) {
  return program({"i"}, {{QOp::Enter, s(0)},
                         {QOp::Read, {}, {}, s(1)},
                         {QOp::JNe, s(1), c(100), j(4)},
                         {QOp::Jmp, {}, {}, j(9)},
                         {QOp::Mul, s(1), c(k), t(0)},
                         {QOp::Write, t(0)},
                         {QOp::Add, s(1), c(1), t(1)},
                         {QOp::Assign, t(1), {}, s(1)},
                         {QOp::Jmp, {}, {}, j(2)},
                         {QOp::Ret}});
}

TEST_CASE("删除归纳变量：i <> 100 且乘数 3 是奇数，回绕下一一对应，不必知道初值；乘数 4 就不行") {
  Module odd = until_hundred(3);
  std::vector<Remark> remarks;
  CHECK(iv_only(odd, remarks));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv", "写成 t0 <> 300"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv", "乘数 3 是奇数，在 32 位回绕下可逆"));
  check_all_levels(until_hundred(3), "97", {291, 294, 297});
  check_all_levels(until_hundred(3), "100", {});

  Module even = until_hundred(4);
  remarks.clear();
  CHECK(iv_only(even, remarks));
  CHECK(has_remark(remarks, RemarkKind::Missed, "iv", "i 进入循环时的值不是常数，算不出它的取值范围"));
  CHECK(listing(even).find("(j<>, i, 100,") != std::string::npos);
  check_all_levels(until_hundred(4), "98", {392, 396});
}

TEST_CASE("删除归纳变量：i 的递归赋值在内层循环中，每轮加 3，越过上界后 2 * i 回绕，拒绝") {
  // i := 1073741815; s := 0;
  // while i <= 1073741821 do begin j := 0; while j < 3 do begin i := i + 1; j := j + 1 end;
  //   t0 := i * 2; s := s + t0 end; write(s)
  // 外层每轮 i 加 3：815、818、821 都满足条件，到 824 离开，此时 2 * i 已经回绕成负数。
  // 若按“每轮加 1”算范围（815…822，2 * i 不溢出）把条件改成 t0 <= 2147483642，824 时 t0 是
  // -2147483648，循环不会停。
  const Module m = program({"i", "j", "s"}, {{QOp::Enter, s(0)},
                                            {QOp::Assign, c(1073741815), {}, s(1)},
                                            {QOp::Assign, c(0), {}, s(3)},
                                            {QOp::JLe, s(1), c(1073741821), j(5)},  // 3  外层入口
                                            {QOp::Jmp, {}, {}, j(17)},
                                            {QOp::Assign, c(0), {}, s(2)},
                                            {QOp::JLt, s(2), c(3), j(8)},  // 6  内层入口
                                            {QOp::Jmp, {}, {}, j(13)},
                                            {QOp::Add, s(1), c(1), t(0)},
                                            {QOp::Assign, t(0), {}, s(1)},
                                            {QOp::Add, s(2), c(1), t(1)},
                                            {QOp::Assign, t(1), {}, s(2)},
                                            {QOp::Jmp, {}, {}, j(6)},
                                            {QOp::Mul, s(1), c(2), t(2)},  // 13
                                            {QOp::Add, s(3), t(2), t(3)},
                                            {QOp::Assign, t(3), {}, s(3)},
                                            {QOp::Jmp, {}, {}, j(3)},
                                            {QOp::Write, s(3)},  // 17
                                            {QOp::Ret}});
  std::vector<Remark> remarks;
  const Module o = optimized(m, 2, &remarks);
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv", "强度削弱：(*, i, 2, t2)"));
  CHECK(has_remark(remarks, RemarkKind::Missed, "iv", "i 的递归赋值在内层循环中，每轮可能加好几次"));
  const Outcome expected = execute(m);
  CHECK(expected.output == std::vector<int>{2147483630});
  CHECK(same_outcome(execute(o), expected));
}

TEST_CASE("删除归纳变量：优先用本来就要递推的 t1 = 2 * i + 7，不为控制条件让 t0 多递推一次") {
  // i := 0; s := 0; while i < 5 do begin s := s + (i * 2 + 7); i := i + 1 end; write(s)
  Module m = program({"i", "s"}, {{QOp::Enter, s(0)},
                                 {QOp::Assign, c(0), {}, s(1)},
                                 {QOp::Assign, c(0), {}, s(2)},
                                 {QOp::JLt, s(1), c(5), j(5)},
                                 {QOp::Jmp, {}, {}, j(12)},
                                 {QOp::Mul, s(1), c(2), t(0)},
                                 {QOp::Add, t(0), c(7), t(1)},
                                 {QOp::Add, s(2), t(1), t(2)},
                                 {QOp::Assign, t(2), {}, s(2)},
                                 {QOp::Add, s(1), c(1), t(3)},
                                 {QOp::Assign, t(3), {}, s(1)},
                                 {QOp::Jmp, {}, {}, j(3)},
                                 {QOp::Write, s(2)},
                                 {QOp::Ret}});
  const Module original = m;
  std::vector<Remark> remarks;
  CHECK(iv_only(m, remarks));
  CHECK_EQ(listing(m), std::string("(enter, iv, -, -); (:=, 0, -, i); (:=, 0, -, s); "
                                   "(*, i, 2, t0); (+, t0, 7, t1); (j<, t1, 17, (7)); "
                                   "(j, -, -, (11)); (+, s, t1, t2); (:=, t2, -, s); "
                                   "(+, t1, 2, t1); (j, -, -, (5)); (write, s, -, -); "
                                   "(ret, -, -, -)"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv", "削弱后循环中不再有人引用 t0"));
  check_all_levels(original, "", {55});
}

TEST_CASE("强度削弱：i 递减、乘数为负时，控制条件 i > 0 改成 t0 < 0") {
  // i := 20; while i > 0 do begin t0 := i * -3; write(t0); i := i - 2 end
  const Module m = program({"i"}, {{QOp::Enter, s(0)},
                                  {QOp::Assign, c(20), {}, s(1)},
                                  {QOp::JGt, s(1), c(0), j(4)},
                                  {QOp::Jmp, {}, {}, j(9)},
                                  {QOp::Mul, s(1), c(-3), t(0)},
                                  {QOp::Write, t(0)},
                                  {QOp::Sub, s(1), c(2), t(1)},
                                  {QOp::Assign, t(1), {}, s(1)},
                                  {QOp::Jmp, {}, {}, j(2)},
                                  {QOp::Ret}});
  Module o = m;
  std::vector<Remark> remarks;
  CHECK(iv_only(o, remarks));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv", "i 每次加 -2，t0 跟着加 6"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv", "写成 t0 < 0"));
  check_all_levels(m, "", {-60, -54, -48, -42, -36, -30, -24, -18, -12, -6});
}

TEST_CASE("强度削弱：循环里的 call 可能改写 i，i 不是基本归纳变量") {
  // 过程 p：i := i + 5。i := 0; while i < 20 do begin t0 := i * 3; write(t0); call p; i := i + 1 end
  Module m;
  m.symbols = {main_symbol("iv"), variable(1, "i", 0, 3), procedure(2, "p", 0)};
  m.functions = {{0,
                  0,
                  {{QOp::Enter, s(0)},
                   {QOp::Assign, c(0), {}, s(1)},
                   {QOp::JLt, s(1), c(20), j(4)},
                   {QOp::Jmp, {}, {}, j(10)},
                   {QOp::Mul, s(1), c(3), t(0)},
                   {QOp::Write, t(0)},
                   {QOp::Call, s(2), c(0)},
                   {QOp::Add, s(1), c(1), t(1)},
                   {QOp::Assign, t(1), {}, s(1)},
                   {QOp::Jmp, {}, {}, j(2)},
                   {QOp::Ret}}},
                 {2, 1, {{QOp::Enter, s(2)}, {QOp::Add, s(1), c(5), s(1)}, {QOp::Ret}}}};
  Module o = m;
  std::vector<Remark> remarks;
  CHECK(!iv_only(o, remarks));
  CHECK_EQ(count_remarks(remarks, RemarkKind::Applied, ""), std::size_t{0});
  check_all_levels(m, "", {0, 18, 36, 54});
}

TEST_CASE("强度削弱：乘数 n 不是常数，不削弱") {
  // read(n); i := 0; while i < 3 do begin t0 := i * n; write(t0); i := i + 1 end
  const Module m = program({"i", "n"}, {{QOp::Enter, s(0)},
                                       {QOp::Read, {}, {}, s(2)},
                                       {QOp::Assign, c(0), {}, s(1)},
                                       {QOp::JLt, s(1), c(3), j(5)},
                                       {QOp::Jmp, {}, {}, j(10)},
                                       {QOp::Mul, s(1), s(2), t(0)},
                                       {QOp::Write, t(0)},
                                       {QOp::Add, s(1), c(1), t(1)},
                                       {QOp::Assign, t(1), {}, s(1)},
                                       {QOp::Jmp, {}, {}, j(3)},
                                       {QOp::Ret}});
  Module o = m;
  std::vector<Remark> remarks;
  CHECK(!iv_only(o, remarks));
  CHECK(has_remark(remarks, RemarkKind::Missed, "iv", "乘数 n 不是常数"));
  check_all_levels(m, "5", {0, 5, 10});
}

TEST_CASE("强度削弱：二重循环，内层削弱 j * 4，外层削弱外提出来的 i * 10") {
  // s := 0; i := 0; while i < 4 do begin j := 0; while j < 3 do begin
  //   s := s + (i * 10 + j * 4); j := j + 1 end; i := i + 1 end; write(s)
  const Module m = program({"i", "j", "s"}, {{QOp::Enter, s(0)},
                                            {QOp::Assign, c(0), {}, s(3)},
                                            {QOp::Assign, c(0), {}, s(1)},
                                            {QOp::JLt, s(1), c(4), j(5)},  // 3  外层入口
                                            {QOp::Jmp, {}, {}, j(19)},
                                            {QOp::Assign, c(0), {}, s(2)},
                                            {QOp::JLt, s(2), c(3), j(8)},  // 6  内层入口
                                            {QOp::Jmp, {}, {}, j(16)},
                                            {QOp::Mul, s(1), c(10), t(0)},
                                            {QOp::Mul, s(2), c(4), t(1)},
                                            {QOp::Add, t(0), t(1), t(2)},
                                            {QOp::Add, s(3), t(2), t(3)},
                                            {QOp::Assign, t(3), {}, s(3)},
                                            {QOp::Add, s(2), c(1), t(4)},
                                            {QOp::Assign, t(4), {}, s(2)},
                                            {QOp::Jmp, {}, {}, j(6)},
                                            {QOp::Add, s(1), c(1), t(5)},
                                            {QOp::Assign, t(5), {}, s(1)},
                                            {QOp::Jmp, {}, {}, j(3)},
                                            {QOp::Write, s(3)},
                                            {QOp::Ret}});
  std::vector<Remark> remarks;
  const Module o = optimized(m, 2, &remarks);
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv", "强度削弱：(*, j, 4, t1)"));
  CHECK(has_remark(remarks, RemarkKind::Applied, "iv", "强度削弱：(*, i, 10, t0)"));
  check_all_levels(m, "", {228});
}

// ---------- 随机程序：计数循环 + 计数器的线性式，三档输出必须一致 ----------

// 计数循环的初值、步长、比较方式、上下界、出口写法都随机；循环体里有计数器乘常数、再加不变量的
// 链、读写全局变量、嵌套循环、偶尔 call；循环后偶尔还引用计数器。上下界保证循环会结束。
class IvProgram {
 public:
  IvProgram(unsigned seed) : rng_(seed) {}

  Module build() {
    const SymId kP = 8;  // 过程 p
    Module m;
    m.symbols = {main_symbol("rnd"),     variable(1, "v0", 0, 3), variable(2, "v1", 0, 4),
                 variable(3, "v2", 0, 5), variable(4, "v3", 0, 6), variable(5, "c0", 0, 7),
                 variable(6, "c1", 0, 8), variable(7, "c2", 0, 9), procedure(kP, "p", 0)};
    std::vector<Quad> top{{QOp::Enter, s(0)}};
    code_ = &top;
    for (SymId v = 1; v <= 4; ++v) top.push_back({QOp::Assign, c(pick(11) - 5), {}, s(v)});
    for (int n = 2 + pick(3); n-- > 0;) loop();
    for (SymId v = 1; v <= 4; ++v) top.push_back({QOp::Write, s(v)});
    top.push_back({QOp::Ret});
    const std::vector<Quad> p{{QOp::Enter, s(kP)},
                              {QOp::Add, s(1), c(1), t(0)},
                              {QOp::Assign, t(0), {}, s(1)},
                              {QOp::Ret}};
    m.functions = {{0, 0, top}, {kP, 1, p}};
    return m;
  }

 private:
  int pick(int n) { return std::uniform_int_distribution<int>(0, n - 1)(rng_); }
  Operand fresh() { return t(next_temp_++); }
  std::size_t emit(Quad q) {
    code_->push_back(q);
    return code_->size() - 1;
  }
  std::uint32_t here() const { return (std::uint32_t)code_->size(); }
  void patch(std::size_t at) { (*code_)[at].res = j(here()); }

  void loop() {
    if (depth_ >= 3) return;
    const SymId counter = (SymId)(5 + depth_);
    // 初值：多数是常数，少数先给全局变量赋常数再复写过来（编译时看不出初值）
    const int init = pick(21) - 10;
    if (pick(4) == 0) {
      emit({QOp::Assign, c(init), {}, s(4)});
      emit({QOp::Assign, s(4), {}, s(counter)});
    } else {
      emit({QOp::Assign, c(init), {}, s(counter)});
    }
    const int step = (1 + pick(3)) * (pick(2) ? 1 : -1);
    const bool twice = pick(5) == 0;  // 每轮递归赋值两次
    const int per_round = twice ? 2 * step : step;
    const int rounds = pick(6);
    QOp rel;
    int bound;
    int kind = pick(3);
    if (kind == 0) {  // 计数器 < 上界（步长为负时是 >）
      rel = per_round > 0 ? QOp::JLt : QOp::JGt;
      bound = init + rounds * per_round;
    } else if (kind == 1) {  // 计数器 <= 上界（步长为负时是 >=）
      rel = per_round > 0 ? QOp::JLe : QOp::JGe;
      bound = init + rounds * per_round - per_round / std::abs(per_round);
    } else {  // 计数器 <> 上界
      rel = QOp::JNe;
      bound = init + rounds * per_round;
    }
    const std::size_t head = here();
    std::size_t leave;
    const bool swap = pick(2);
    if (pick(2)) {  // B 的写法：条件真跳进循环体，否则跳出
      const std::size_t truth = emit(test_quad(rel, swap, counter, bound));
      leave = emit({QOp::Jmp});
      patch(truth);
    } else {  // 课件的写法：条件不成立时跳出，顺序流入循环体
      leave = emit(test_quad(negate(rel), swap, counter, bound));
    }
    ++depth_;
    for (int n = 1 + pick(4); n-- > 0;) statement(counter);
    --depth_;
    for (int k = twice ? 2 : 1; k-- > 0;) {
      if (pick(2)) {
        const Operand bumped = fresh();
        emit({QOp::Add, s(counter), c(step), bumped});
        emit({QOp::Assign, bumped, {}, s(counter)});
      } else {
        emit({QOp::Add, s(counter), c(step), s(counter)});
      }
    }
    emit({QOp::Jmp, {}, {}, j((std::uint32_t)head)});
    patch(leave);
    if (pick(4) == 0) emit({QOp::Write, s(counter)});  // 循环后还引用计数器
  }

  void statement(SymId counter) {
    switch (pick(depth_ < 3 ? 6 : 5)) {
      case 0:
      case 1: {  // 计数器乘常数（偶尔是大常数，制造溢出），可能再加一个不变量
        static const int kFactors[] = {2, 3, 4, 5, -3, 7, 10, 100000000};
        const Operand prod = fresh();
        const Operand factor = c(kFactors[pick(8)]);
        if (pick(2))
          emit({QOp::Mul, s(counter), factor, prod});
        else
          emit({QOp::Mul, factor, s(counter), prod});
        Operand value = prod;
        if (pick(2)) {
          const Operand sum = fresh();
          emit({pick(2) ? QOp::Add : QOp::Sub, prod, pick(2) ? c(pick(9) - 4) : s(3), sum});
          value = sum;
        }
        if (pick(2))
          emit({QOp::Write, value});
        else
          emit({QOp::Assign, value, {}, s(1 + pick(2))});
        break;
      }
      case 2: {  // 全局变量做运算
        const Operand r = fresh();
        emit({QOp::Add, s(1 + pick(4)), s(1 + pick(4)), r});
        emit({QOp::Assign, r, {}, s(1 + pick(2))});
        break;
      }
      case 3: emit({QOp::Write, pick(3) ? s(1 + pick(4)) : s(counter)}); break;
      case 4:
        if (pick(3) == 0)
          emit({QOp::Call, s(8), c(0)});
        else
          emit({QOp::Write, s(1 + pick(4))});
        break;
      default: loop(); break;
    }
  }

  // 控制条件：swap 为假时是 (op, 计数器, 上界)，为真时把两边对调写成 (op', 上界, 计数器)
  static Quad test_quad(QOp op, bool swap, SymId counter, int bound) {
    if (swap) return Quad{mirror_of(op), c(bound), s(counter), {}};
    return Quad{op, s(counter), c(bound), {}};
  }

  static QOp mirror_of(QOp op) {
    switch (op) {
      case QOp::JLt: return QOp::JGt;
      case QOp::JLe: return QOp::JGe;
      case QOp::JGt: return QOp::JLt;
      case QOp::JGe: return QOp::JLe;
      default: return op;
    }
  }
  static QOp negate(QOp op) {
    switch (op) {
      case QOp::JLt: return QOp::JGe;
      case QOp::JLe: return QOp::JGt;
      case QOp::JGt: return QOp::JLe;
      case QOp::JGe: return QOp::JLt;
      case QOp::JEq: return QOp::JNe;
      default: return QOp::JEq;
    }
  }

  std::mt19937 rng_;
  std::vector<Quad>* code_ = nullptr;
  long long next_temp_ = 0;
  int depth_ = 0;
};

TEST_CASE("强度削弱与删除归纳变量：500 个随机计数循环程序在 -O0/-O1/-O2 下输出一致") {
  int reduced = 0, eliminated = 0, refused = 0;
  for (unsigned seed = 1; seed <= 500; ++seed) {
    const Module m = IvProgram(seed).build();
    const Outcome expected = execute(m);
    CHECK(!expected.timeout && !expected.trapped);
    for (int level = 1; level <= 2; level++) {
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
      if (!same_outcome(got, expected))
        ::check::fail(__FILE__, __LINE__,
                      "种子 " + std::to_string(seed) + " -O" + std::to_string(level) +
                          " 与 -O0 不一致\n优化前：" + listing(m) + "\n优化后：" + listing(o));
      if (level != 2) continue;
      if (count_remarks(remarks, RemarkKind::Applied, "强度削弱") > 0) reduced++;
      if (count_remarks(remarks, RemarkKind::Applied, "删除归纳变量") > 0) eliminated++;
      if (count_remarks(remarks, RemarkKind::Missed, "不删除归纳变量") > 0) refused++;
    }
  }
  // 随机程序确实走到了削弱、删除、拒绝删除三条路，测试才有意义
  CHECK(reduced >= 300);
  CHECK(eliminated >= 100);
  CHECK(refused >= 100);
}

}  // namespace
