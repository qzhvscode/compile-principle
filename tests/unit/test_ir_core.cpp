#include <initializer_list>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "../../src/ir/ir_json.hpp"
#include "check.hpp"

namespace {

using namespace pl0;
using namespace pl0::ir;
using Q = QOp;
using O = Operand;
constexpr O kNone{};

Symbol proc_symbol(SymId id, SymId parent, std::int32_t declaration_level) {
  Symbol s;
  s.id = id;
  s.kind = SymKind::Proc;
  s.scope = parent;
  s.level = declaration_level;
  s.frame_size = 3;
  return s;
}

Symbol slot(SymId id, SymId owner, std::int32_t level, std::int32_t offset,
            SymKind kind = SymKind::Var) {
  Symbol s;
  s.id = id;
  s.kind = kind;
  s.scope = owner;
  s.level = level;
  s.offset = offset;
  return s;
}

void expect_logic(auto&& operation, std::string_view detail) {
  try {
    operation();
    CHECK(false);
  } catch (const std::logic_error& error) {
    CHECK(std::string_view{error.what()}.find(detail) != std::string_view::npos);
  }
}

void check_operand(O actual, O expected) {
  CHECK(actual.kind == expected.kind);
  CHECK_EQ(actual.value, expected.value);
}

void check_code(const Function& f, std::initializer_list<Quad> expected) {
  CHECK_EQ(f.code.size(), expected.size());
  if (f.code.size() != expected.size()) return;
  std::size_t i = 0;
  for (const auto& want : expected) {
    const auto& got = f.code[i++];
    CHECK(got.op == want.op);
    check_operand(got.a1, want.a1);
    check_operand(got.a2, want.a2);
    check_operand(got.res, want.res);
    CHECK_EQ(got.prov, want.prov);
  }
}

void check_patches(const QuadBuilder& builder, SymId proc,
                   std::initializer_list<std::pair<std::uint32_t, std::uint32_t>> expected) {
  auto next = expected.begin();
  const auto& ledger = builder.ledger();
  for (std::size_t i = 0; i < ledger.size(); ++i) {
    const auto& item = ledger[i];
    CHECK_EQ(item.seq, i);
    if (item.op != PatchOp::Backpatch || item.proc != proc) continue;
    CHECK(next != expected.end());
    if (next == expected.end()) return;
    const auto [site, target] = *next++;
    CHECK(item.target == target);
    CHECK(item.sites == std::vector{site});
    CHECK(item.inputs == (std::vector<std::vector<std::uint32_t>>{{site}}));
    CHECK_EQ(item.changes.size(), 1U);
    if (item.changes.size() == 1) {
      CHECK_EQ(item.changes.front().index, site);
      check_operand(item.changes.front().before, kNone);
      check_operand(item.changes.front().after, O::quad_index(target));
    }
  }
  CHECK(next == expected.end());
}

TEST_CASE("IR：嵌套函数的临时量与下标独立，模块按过程符号编号排序") {
  QuadBuilder b;
  b.begin_function(0, 0);
  check_operand(b.newtemp(), O::temp(0));
  b.begin_function(3, 1);
  CHECK_EQ(b.nextquad(), 0U);
  check_operand(b.newtemp(), O::temp(0));
  b.begin_function(2, 2);
  CHECK_EQ(b.nextquad(), 0U);
  check_operand(b.newtemp(), O::temp(0));
  CHECK_EQ(b.emit(Q::Enter, O::sym(2)), 0U);
  CHECK_EQ(b.emit(Q::Ret), 1U);
  b.end_function();
  CHECK_EQ(b.nextquad(), 0U);
  check_operand(b.newtemp(), O::temp(1));
  b.emit(Q::Enter, O::sym(3));
  b.emit(Q::Ret);
  b.end_function();
  CHECK_EQ(b.nextquad(), 0U);
  check_operand(b.newtemp(), O::temp(1));
  b.begin_function(1, 1);
  b.emit(Q::Enter, O::sym(1));
  b.emit(Q::Ret);
  b.end_function();
  b.emit(Q::Enter, O::sym(0));
  b.emit(Q::Ret);
  b.end_function();

  const auto m = b.finish_module({proc_symbol(0, kNoSym, -1), proc_symbol(1, 0, 0),
                                  proc_symbol(2, 3, 1), proc_symbol(3, 0, 0)});
  CHECK_EQ(m.functions.size(), 4U);
  if (m.functions.size() != 4) return;
  for (std::size_t i = 0; i < m.functions.size(); ++i) {
    CHECK_EQ(m.functions[i].proc, i);
    CHECK_EQ(m.symbols[i].id, i);
  }
  CHECK_EQ(m.functions[0].level, 0);
  CHECK_EQ(m.functions[1].level, 1);
  CHECK_EQ(m.functions[2].level, 2);
  CHECK_EQ(m.functions[3].level, 1);
}

TEST_CASE("IR：算术样例逐条匹配手写四元式") {
  QuadBuilder b;
  b.begin_function(0, 0);
  b.emit(Q::Enter, O::sym(0));
  const auto x = O::sym(1);
  b.emit(Q::Assign, O::constant(1), kNone, x);
  const auto product = b.newtemp();
  b.emit(Q::Mul, O::constant(2), O::constant(3), product);
  const auto result = b.newtemp();
  b.emit(Q::Add, x, product, result);
  b.emit(Q::Write, result);
  b.emit(Q::Ret);
  b.end_function();

  const auto m = b.finish_module({proc_symbol(0, kNoSym, -1), slot(1, 0, 0, 3)});
  check_code(m.functions.front(), {{Q::Enter, O::sym(0)},
                                   {Q::Assign, O::constant(1), kNone, x},
                                   {Q::Mul, O::constant(2), O::constant(3), O::temp(0)},
                                   {Q::Add, x, O::temp(0), O::temp(1)},
                                   {Q::Write, O::temp(1)},
                                   {Q::Ret}});
}

TEST_CASE("IR：分支循环手算回填 2→4、6→7、5→9、8→10、3→13") {
  QuadBuilder b;
  const auto x = O::sym(1);
  b.begin_function(0, 0);
  b.emit(Q::Enter, O::sym(0));
  b.emit(Q::Assign, O::constant(0), kNone, x);
  const auto loop_head = b.nextquad();
  const auto loop_true = b.makelist(b.emit(Q::JLt, x, O::constant(3)));
  const auto loop_false = b.makelist(b.emit(Q::Jmp));
  b.backpatch(loop_true, b.nextquad());
  const auto t0 = b.newtemp();
  b.emit(Q::Odd, x, kNone, t0);
  const auto if_false = b.makelist(b.emit(Q::Jz, t0));
  const auto if_true = b.makelist(b.emit(Q::Jmp));
  b.backpatch(if_true, b.nextquad());
  b.emit(Q::Write, x);
  const auto end_if = b.makelist(b.emit(Q::Jmp));
  b.backpatch(if_false, b.nextquad());
  b.emit(Q::Write, O::constant(0));
  b.backpatch(end_if, b.nextquad());
  const auto t1 = b.newtemp();
  b.emit(Q::Add, x, O::constant(1), t1);
  b.emit(Q::Assign, t1, kNone, x);
  b.emit(Q::Jmp, kNone, kNone, O::quad_index(loop_head));
  b.backpatch(loop_false, b.nextquad());
  b.emit(Q::Ret);
  b.end_function();

  const auto m = b.finish_module({proc_symbol(0, kNoSym, -1), slot(1, 0, 0, 3)});
  check_code(m.functions.front(), {{Q::Enter, O::sym(0)},
                                   {Q::Assign, O::constant(0), kNone, x},
                                   {Q::JLt, x, O::constant(3), O::quad_index(4)},
                                   {Q::Jmp, kNone, kNone, O::quad_index(13)},
                                   {Q::Odd, x, kNone, O::temp(0)},
                                   {Q::Jz, O::temp(0), kNone, O::quad_index(9)},
                                   {Q::Jmp, kNone, kNone, O::quad_index(7)},
                                   {Q::Write, x},
                                   {Q::Jmp, kNone, kNone, O::quad_index(10)},
                                   {Q::Write, O::constant(0)},
                                   {Q::Add, x, O::constant(1), O::temp(1)},
                                   {Q::Assign, O::temp(1), kNone, x},
                                   {Q::Jmp, kNone, kNone, O::quad_index(2)},
                                   {Q::Ret}});
  check_patches(b, 0, {{2, 4}, {6, 7}, {5, 9}, {8, 10}, {3, 13}});
}

TEST_CASE("IR：递归阶乘的 fact 和主程序逐条匹配手算表") {
  QuadBuilder b;
  const auto demo = O::sym(0);
  const auto n = O::sym(2);
  const auto r = O::sym(3);
  const auto fact = O::sym(4);
  const auto k = O::sym(5);
  const auto one = O::constant(1);
  const auto zero = O::constant(0);
  const auto ten = O::constant(10);
  b.begin_function(0, 0);
  b.begin_function(4, 1);
  b.emit(Q::Enter, fact);
  const auto base = b.makelist(b.emit(Q::JLe, k, one));
  const auto recur = b.makelist(b.emit(Q::Jmp));
  b.backpatch(base, b.nextquad());
  b.emit(Q::Assign, one, kNone, r);
  const auto finish_fact = b.makelist(b.emit(Q::Jmp));
  b.backpatch(recur, b.nextquad());
  const auto argument = b.newtemp();
  b.emit(Q::Sub, k, one, argument);
  b.emit(Q::Param, argument);
  b.emit(Q::Call, fact, one);
  const auto product = b.newtemp();
  b.emit(Q::Mul, r, k, product);
  b.emit(Q::Assign, product, kNone, r);
  b.backpatch(finish_fact, b.nextquad());
  b.emit(Q::Ret);
  b.end_function();

  b.emit(Q::Enter, demo);
  b.emit(Q::Read, kNone, kNone, n);
  const auto too_big = b.makelist(b.emit(Q::JGt, n, ten));
  const auto run_fact = b.makelist(b.emit(Q::Jmp));
  b.backpatch(too_big, b.nextquad());
  b.emit(Q::Write, zero);
  const auto finish_demo = b.makelist(b.emit(Q::Jmp));
  b.backpatch(run_fact, b.nextquad());
  b.emit(Q::Param, n);
  b.emit(Q::Call, fact, one);
  b.emit(Q::Write, r);
  b.backpatch(finish_demo, b.nextquad());
  b.emit(Q::Ret);
  b.end_function();

  auto root = proc_symbol(0, kNoSym, -1);
  root.frame_size = 5;
  auto max = slot(1, 0, 0, 0, SymKind::Const);
  max.value = 10;
  auto f = proc_symbol(4, 0, 0);
  f.params = {5};
  f.frame_size = 4;
  const auto m = b.finish_module(
      {root, max, slot(2, 0, 0, 3), slot(3, 0, 0, 4), f, slot(5, 4, 1, 3, SymKind::Param)});
  CHECK_EQ(m.functions.size(), 2U);
  if (m.functions.size() != 2) return;
  check_code(m.functions[1], {{Q::Enter, fact},
                              {Q::JLe, k, one, O::quad_index(3)},
                              {Q::Jmp, kNone, kNone, O::quad_index(5)},
                              {Q::Assign, one, kNone, r},
                              {Q::Jmp, kNone, kNone, O::quad_index(10)},
                              {Q::Sub, k, one, O::temp(0)},
                              {Q::Param, O::temp(0)},
                              {Q::Call, fact, one},
                              {Q::Mul, r, k, O::temp(1)},
                              {Q::Assign, O::temp(1), kNone, r},
                              {Q::Ret}});
  check_code(m.functions[0], {{Q::Enter, demo},
                              {Q::Read, kNone, kNone, n},
                              {Q::JGt, n, ten, O::quad_index(4)},
                              {Q::Jmp, kNone, kNone, O::quad_index(6)},
                              {Q::Write, zero},
                              {Q::Jmp, kNone, kNone, O::quad_index(9)},
                              {Q::Param, n},
                              {Q::Call, fact, one},
                              {Q::Write, r},
                              {Q::Ret}});
  check_patches(b, 4, {{1, 3}, {2, 5}, {4, 10}});
  check_patches(b, 0, {{2, 4}, {3, 6}, {5, 9}});
}

TEST_CASE("IR：合并去重保持顺序，失败的回填不部分改写") {
  QuadBuilder b;
  b.begin_function(0, 0);
  b.emit(Q::Enter, O::sym(0));
  const auto a = b.makelist(b.emit(Q::Jmp));
  const auto c = b.makelist(b.emit(Q::Jmp));
  const auto pair = b.merge(c, a);
  const auto chain = b.merge(pair, c);
  CHECK((b.ledger().back().sites == std::vector<std::uint32_t>{2, 1}));
  CHECK((b.ledger().back().inputs == std::vector<std::vector<std::uint32_t>>{{2, 1}, {2}}));
  const auto count = b.ledger().size();
  expect_logic([&] { b.makelist(0); }, "不是跳转");
  expect_logic([&] { b.makelist(3); }, "超出当前函数");
  expect_logic([&] { b.backpatch(chain, b.nextquad() + 1); }, "超过当前下一条");
  CHECK_EQ(b.ledger().size(), count);
  b.backpatch(a, b.nextquad());
  expect_logic([&] { b.backpatch(chain, b.nextquad()); }, "重复回填");
  expect_logic([&] { b.merge(a, c); }, "重复回填");
  CHECK_EQ(b.ledger().size(), count + 1);
  b.backpatch(c, b.nextquad());  // 若前次失败已部分改写，这里就会报重复回填。
  b.emit(Q::Ret);
  b.end_function();
}

TEST_CASE("IR：回填链不能跨函数或跨构建器，即使下标相同") {
  QuadBuilder b;
  b.begin_function(0, 0);
  b.begin_function(2, 1);
  b.emit(Q::Enter, O::sym(2));
  const auto child = b.makelist(b.emit(Q::Jmp));
  b.backpatch(child, b.nextquad());
  b.emit(Q::Ret);
  b.end_function();
  b.emit(Q::Enter, O::sym(0));
  const auto main = b.makelist(b.emit(Q::Jmp));
  expect_logic([&] { b.merge(main, child); }, "其他函数");
  expect_logic([&] { b.backpatch(child, 1); }, "其他函数");

  QuadBuilder another;
  another.begin_function(0, 0);
  another.emit(Q::Enter, O::sym(0));
  another.emit(Q::Jmp);
  expect_logic([&] { another.backpatch(main, 1); }, "其他函数");
  b.backpatch(b.merge({}, main), b.nextquad());
  b.emit(Q::Ret);
  b.end_function();
}

TEST_CASE("IR：收尾拒绝未填、未发射和非下标的跳转目标") {
  QuadBuilder b;
  b.begin_function(0, 0);
  b.emit(Q::Enter, O::sym(0));
  const auto site = b.makelist(b.emit(Q::Jmp));
  expect_logic([&] { b.end_function(); }, "未回填跳转");
  b.backpatch(site, b.nextquad());
  expect_logic([&] { b.end_function(); }, "超出函数代码范围");
  b.emit(Q::Ret);
  b.end_function();

  for (auto target : {O::label(0), O{O::Kind::QuadIndex, -1}}) {
    QuadBuilder bad;
    bad.begin_function(0, 0);
    bad.emit(Q::Enter, O::sym(0));
    bad.emit(Q::Jmp, kNone, kNone, target);
    bad.emit(Q::Ret);
    expect_logic([&] { bad.end_function(); }, "跳转目标");
  }
}

TEST_CASE("IR：模块组装拒绝未结束函数、缺主程序、重复过程与错位符号") {
  QuadBuilder b;
  expect_logic([&] { b.end_function(); }, "没有活跃函数");
  expect_logic([&] { b.finish_module({}); }, "缺少");
  b.begin_function(1, 1);
  expect_logic([&] { b.finish_module({}); }, "尚未结束");
  expect_logic([&] { b.begin_function(1, 1); }, "重复");
  b.emit(Q::Enter, O::sym(1));
  b.emit(Q::Ret);
  b.end_function();
  expect_logic([&] { b.begin_function(1, 1); }, "重复");
  expect_logic([&] { b.finish_module({}); }, "缺少");
  b.begin_function(0, 0);
  b.emit(Q::Enter, O::sym(0));
  b.emit(Q::Ret);
  b.end_function();
  expect_logic([&] { b.finish_module({proc_symbol(1, kNoSym, -1)}); }, "下标一致");
  expect_logic([&] { b.finish_module({proc_symbol(0, kNoSym, -1)}); }, "没有对应");

  // 完整性检查：已声明的 Proc 符号缺少对应已建函数。
  QuadBuilder missing_fn;
  missing_fn.begin_function(0, 0);
  missing_fn.emit(Q::Enter, O::sym(0));
  missing_fn.emit(Q::Ret);
  missing_fn.end_function();
  expect_logic(
      [&] { missing_fn.finish_module({proc_symbol(0, kNoSym, -1), proc_symbol(1, 0, 0)}); },
      "缺少对应的已建函数");

  // 完整性检查：Call 指令的 a1 未指向已建函数（非 Sym 或指向变量/不存在的函数）。
  for (auto bad_target : {O::constant(0), O::sym(1), O::sym(9)}) {
    QuadBuilder bad_call;
    bad_call.begin_function(0, 0);
    bad_call.emit(Q::Enter, O::sym(0));
    bad_call.emit(Q::Call, bad_target, O::constant(0));
    bad_call.emit(Q::Ret);
    bad_call.end_function();
    expect_logic([&] { bad_call.finish_module({proc_symbol(0, kNoSym, -1), slot(1, 0, 0, 3)}); },
                 "未指向已建函数");
  }
}

TEST_CASE("IR：导出的 quad 与 backpatch 数组覆盖全部契约字段") {
  QuadBuilder b;
  b.begin_function(0, 0);
  b.emit(Q::Enter, O::sym(0), kNone, kNone, 1);
  b.emit(Q::Label, kNone, kNone, O::label(19), 2);
  b.emit(Q::Neg, O::constant(-4), kNone, b.newtemp(), 3);
  const auto site = b.makelist(b.emit(Q::Jmp, kNone, kNone, kNone, 4), 10);
  const auto joined = b.merge({}, site, 11);
  b.backpatch(joined, b.nextquad(), 12);
  b.emit(Q::Ret);
  b.end_function();

  const auto m = b.finish_module({proc_symbol(0, kNoSym, -1)});
  CHECK_EQ(
      quad_json(m),
      R"([{"proc":0,"level":0,"prov":0,"code":[)"
      R"({"index":0,"op":20,"a1":{"kind":"Sym","value":0},"a2":{"kind":"None","value":0},"res":{"kind":"None","value":0},"prov":1},)"
      R"({"index":1,"op":16,"a1":{"kind":"None","value":0},"a2":{"kind":"None","value":0},"res":{"kind":"Label","value":19},"prov":2},)"
      R"({"index":2,"op":5,"a1":{"kind":"Const","value":-4},"a2":{"kind":"None","value":0},"res":{"kind":"Temp","value":0},"prov":3},)"
      R"({"index":3,"op":8,"a1":{"kind":"None","value":0},"a2":{"kind":"None","value":0},"res":{"kind":"QuadIndex","value":4},"prov":4},)"
      R"({"index":4,"op":19,"a1":{"kind":"None","value":0},"a2":{"kind":"None","value":0},"res":{"kind":"None","value":0},"prov":0}]}])");
  CHECK_EQ(
      backpatch_json(b.ledger()),
      R"([{"seq":0,"op":"makelist","proc":0,"prov":10,"inputs":[],"sites":[3],"target":null,"changes":[]},)"
      R"({"seq":1,"op":"merge","proc":0,"prov":11,"inputs":[[],[3]],"sites":[3],"target":null,"changes":[]},)"
      R"({"seq":2,"op":"backpatch","proc":0,"prov":12,"inputs":[[3]],"sites":[3],"target":4,)"
      R"("changes":[{"index":3,"before":{"kind":"None","value":0},"after":{"kind":"QuadIndex","value":4}}]}])");
  CHECK_EQ(quad_json({}), "[]");
  CHECK_EQ(backpatch_json({}), "[]");
}

}  // namespace
