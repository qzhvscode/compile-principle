// 扩展四元式契约（数组、数组形参/指针、函数返回值）的后端映射、VM 实跑、
// 优化器保守策略及多形态导出测试。
#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "../../src/backend/backend.hpp"
#include "../../src/backend/module.hpp"
#include "../../src/ir/forms.hpp"
#include "../../src/ir/ir_json.hpp"
#include "../../src/opt/liveness.hpp"
#include "../../src/opt/quad_util.hpp"
#include "../../src/vm/vm.hpp"
#include "check.hpp"
#include "pl0/opt.hpp"
#include "pl0/quad.hpp"

namespace {

using namespace pl0;
using namespace pl0::backend;
using V = Operand;

Symbol make_sym(SymId id, std::string name, SymKind kind, std::int32_t level,
                std::int32_t offset = 0, SymId scope = 0) {
  Symbol s;
  s.id = id;
  s.name = std::move(name);
  s.kind = kind;
  s.level = level;
  s.offset = offset;
  s.scope = scope;
  return s;
}

Symbol make_array(SymId id, std::string name, std::int32_t level, std::int32_t offset,
                  std::int32_t length, SymId scope = 0, std::uint32_t element_size = 1) {
  Symbol s = make_sym(id, std::move(name), SymKind::Array, level, offset, scope);
  s.array.dimensions = {ArrayDimension{0, length - 1}};
  s.array.element_size = element_size;
  return s;
}

std::vector<int> run_vm(const Program& program, bool display = false, std::string data = {}) {
  std::istringstream input(data);
  VMOptions options;
  options.display = display;
  VM machine(program, input, options);
  while (!machine.halted()) machine.step();
  return machine.output;
}

/// 逐条比对 compile_module 与文本 .ir 路径生成的 P-code 指令序列（忽略行号/四元式编号）。
void check_code_matches(const Program& from_module, const Program& from_ir) {
  const auto n1 = from_module.code.size();
  const auto n2 = from_ir.code.size();
  CHECK_EQ(n1, n2);
  if (n1 != n2) return;
  for (std::size_t i = 0; i < n1; ++i) {
    const auto& a = from_module.code[i];
    const auto& b = from_ir.code[i];
    CHECK_EQ(std::string(a.name()), std::string(b.name()));
    CHECK_EQ(a.l, b.l);
    CHECK_EQ(a.a, b.a);
    CHECK_EQ(a.bounds, b.bounds);
  }
}

bool quads_equal(const Quad& a, const Quad& b) {
  return a.op == b.op && a.a1.kind == b.a1.kind && a.a1.value == b.a1.value &&
         a.a2.kind == b.a2.kind && a.a2.value == b.a2.value && a.res.kind == b.res.kind &&
         a.res.value == b.res.value && a.prov == b.prov;
}

bool module_code_equal(const Module& a, const Module& b) {
  if (a.functions.size() != b.functions.size()) return false;
  for (std::size_t i = 0; i < a.functions.size(); ++i) {
    const auto& fa = a.functions[i].code;
    const auto& fb = b.functions[i].code;
    if (fa.size() != fb.size()) return false;
    for (std::size_t j = 0; j < fa.size(); ++j) {
      if (!quads_equal(fa[j], fb[j])) return false;
    }
  }
  return true;
}

TEST_CASE("扩展契约：QOp 既有编号不变且新操作紧随 Nop 依次编号") {
  CHECK_EQ(static_cast<int>(QOp::Nop), 23);
  CHECK_EQ(static_cast<int>(QOp::RetVal), 24);
  CHECK_EQ(static_cast<int>(QOp::LoadIdx), 25);
  CHECK_EQ(static_cast<int>(QOp::StoreIdx), 26);
  CHECK_EQ(static_cast<int>(QOp::AddrOf), 27);
  CHECK_EQ(static_cast<int>(QOp::LoadInd), 28);
  CHECK_EQ(static_cast<int>(QOp::StoreInd), 29);

  CHECK_EQ(opt::qop_name(QOp::RetVal), "retval");
  CHECK_EQ(opt::qop_name(QOp::LoadIdx), "loadidx");
  CHECK_EQ(opt::qop_name(QOp::StoreIdx), "storeidx");
  CHECK_EQ(opt::qop_name(QOp::AddrOf), "addr");
  CHECK_EQ(opt::qop_name(QOp::LoadInd), "loadind");
  CHECK_EQ(opt::qop_name(QOp::StoreInd), "storeind");
}

TEST_CASE("扩展四元式：局部数组 10 元素读写、.ir 对拍与 BND 越界保护") {
  const auto c = V::constant;
  const auto s = V::sym;
  const auto t = V::temp;
  const auto j = V::quad_index;

  // 主程序：local a[10]（offset 3..12），local i（offset 13），local sum（offset 14）
  // 写入 a[i] = (i + 1) * 10，随后读回累加输出 550。
  Module m;
  m.symbols = {
      make_sym(0, "main", SymKind::Proc, -1, 0, kNoSym),
      make_array(1, "a", 0, 3, 10, 0, 1),
      make_sym(2, "i", SymKind::Var, 0, 13, 0),
      make_sym(3, "sum", SymKind::Var, 0, 14, 0),
  };
  m.functions = {{0,
                  0,
                  {
                      {QOp::Enter, s(0)},               // 0
                      {QOp::Assign, c(0), {}, s(2)},    // 1: i = 0
                      {QOp::JLt, s(2), c(10), j(4)},    // 2: if i < 10 goto 4
                      {QOp::Jmp, {}, {}, j(9)},         // 3: goto 9
                      {QOp::Add, s(2), c(1), t(0)},     // 4: t0 = i + 1
                      {QOp::Mul, t(0), c(10), t(1)},    // 5: t1 = t0 * 10
                      {QOp::StoreIdx, s(1), s(2), t(1)},// 6: a[i] = t1
                      {QOp::Add, s(2), c(1), s(2)},     // 7: i = i + 1
                      {QOp::Jmp, {}, {}, j(2)},         // 8: goto 2
                      {QOp::Assign, c(0), {}, s(2)},    // 9: i = 0
                      {QOp::Assign, c(0), {}, s(3)},    // 10: sum = 0
                      {QOp::JLt, s(2), c(10), j(13)},   // 11: if i < 10 goto 13
                      {QOp::Jmp, {}, {}, j(17)},        // 12: goto 17
                      {QOp::LoadIdx, s(1), s(2), t(2)}, // 13: t2 = a[i]
                      {QOp::Add, s(3), t(2), s(3)},     // 14: sum = sum + t2
                      {QOp::Add, s(2), c(1), s(2)},     // 15: i = i + 1
                      {QOp::Jmp, {}, {}, j(11)},        // 16: goto 11
                      {QOp::Write, s(3)},               // 17: write sum
                      {QOp::Ret},                       // 18
                  }}};

  const char* expected_ir =
      "proc main -\n"
      "local a 10\n"
      "local i\n"
      "local sum\n"
      "1 1 := 0 - i\n"
      "2 1 j< i 10 4\n"
      "3 1 j - - 9\n"
      "4 1 + i 1 %t0\n"
      "5 1 * %t0 10 %t1\n"
      "6 1 storeidx a i %t1\n"
      "7 1 + i 1 i\n"
      "8 1 j - - 2\n"
      "9 1 := 0 - i\n"
      "10 1 := 0 - sum\n"
      "11 1 j< i 10 13\n"
      "12 1 j - - 17\n"
      "13 1 loadidx a i %t2\n"
      "14 1 + sum %t2 sum\n"
      "15 1 + i 1 i\n"
      "16 1 j - - 11\n"
      "17 1 write sum - -\n"
      "18 1 ret - - -\n"
      "end\n";

  for (bool opt_flag : {false, true}) {
    const auto pg_mod = compile_module(m, {}, opt_flag);
    std::istringstream ir_stream(expected_ir);
    const auto pg_ir = compile_ir(ir_stream, opt_flag);
    check_code_matches(pg_mod, pg_ir);
    for (bool display : {false, true}) {
      const auto out_mod = run_vm(pg_mod, display);
      const auto out_ir = run_vm(pg_ir, display);
      CHECK(out_mod == std::vector<int>{550});
      CHECK(out_mod == out_ir);
    }
  }

  // 越界保护：下标 10 与下标 -1 均必须触发 BND 运行时错误（E5000）。
  for (int bad_idx : {10, -1}) {
    Module oob;
    oob.symbols = {
        make_sym(0, "main", SymKind::Proc, -1, 0, kNoSym),
        make_array(1, "a", 0, 3, 10, 0, 1),
    };
    oob.functions = {{0,
                      0,
                      {
                          {QOp::Enter, s(0)},
                          {QOp::LoadIdx, s(1), c(bad_idx), t(0)},
                          {QOp::Write, t(0)},
                          {QOp::Ret},
                      }}};
    const auto pg = compile_module(oob);
    bool trapped = false;
    std::string message;
    try {
      (void)run_vm(pg);
    } catch (const std::runtime_error& e) {
      trapped = true;
      message = e.what();
    }
    CHECK(trapped);
    CHECK(message.find("E5000") != std::string::npos);
    CHECK(message.find("数组下标越界") != std::string::npos);
  }

  // 非法数组元数据拒绝检查：二维数组、非 0 下界、非法元素大小、帧偏移重叠。
  {
    Module bad = m;
    bad.symbols[1].array.dimensions = {ArrayDimension{0, 2}, ArrayDimension{0, 3}};
    bool rejected = false;
    try {
      (void)compile_module(bad);
    } catch (const std::invalid_argument&) {
      rejected = true;
    }
    CHECK(rejected);
  }
  {
    Module bad = m;
    bad.symbols[1].array.dimensions = {ArrayDimension{1, 10}};
    bool rejected = false;
    try {
      (void)compile_module(bad);
    } catch (const std::invalid_argument&) {
      rejected = true;
    }
    CHECK(rejected);
  }
  {
    Module bad = m;
    bad.symbols[1].array.element_size = 4;
    bool rejected = false;
    try {
      (void)compile_module(bad);
    } catch (const std::invalid_argument&) {
      rejected = true;
    }
    CHECK(rejected);
  }
  {
    Module bad = m;
    bad.symbols[2].offset = 10;  // 落入 a[0..9] 的 3..12 区间内，应检出偏移重叠
    bool rejected = false;
    try {
      (void)compile_module(bad);
    } catch (const std::invalid_argument&) {
      rejected = true;
    }
    CHECK(rejected);
  }
}

TEST_CASE("扩展四元式：数组按地址传参（AddrOf + RefParam + LoadInd/StoreInd）与 .ir 对拍") {
  const auto c = V::constant;
  const auto s = V::sym;
  const auto t = V::temp;
  const auto j = V::quad_index;

  // bump(ref p, val n): 对 i = 0..n-1 执行 p[i] = p[i] + (i + 1)
  // main: a = [3, 7, 11, 15]; bump(addr(a), 4); 输出 a[0..3] => 4, 9, 14, 19
  Module m;
  m.symbols = {
      make_sym(0, "main", SymKind::Proc, -1, 0, kNoSym),
      make_array(1, "a", 0, 3, 4, 0, 1),
      make_sym(2, "i", SymKind::Var, 0, 7, 0),
      make_sym(3, "bump", SymKind::Proc, 0, 0, 0),
      make_sym(4, "p", SymKind::RefParam, 1, 3, 3),
      make_sym(5, "n", SymKind::Param, 1, 4, 3),
      make_sym(6, "k", SymKind::Var, 1, 5, 3),
  };
  m.symbols[3].params = {4, 5};
  m.functions = {
      {0,
       0,
       {
           {QOp::Enter, s(0)},                // 0
           {QOp::StoreIdx, s(1), c(0), c(3)}, // 1
           {QOp::StoreIdx, s(1), c(1), c(7)}, // 2
           {QOp::StoreIdx, s(1), c(2), c(11)},// 3
           {QOp::StoreIdx, s(1), c(3), c(15)},// 4
           {QOp::AddrOf, s(1), {}, t(0)},     // 5: t0 = &a[0]
           {QOp::Param, t(0)},                // 6
           {QOp::Param, c(4)},                // 7
           {QOp::Call, s(3), c(2)},           // 8: bump(t0, 4)
           {QOp::Assign, c(0), {}, s(2)},     // 9: i = 0
           {QOp::JLt, s(2), c(4), j(12)},     // 10
           {QOp::Jmp, {}, {}, j(16)},         // 11
           {QOp::LoadIdx, s(1), s(2), t(1)},  // 12
           {QOp::Write, t(1)},                // 13
           {QOp::Add, s(2), c(1), s(2)},      // 14
           {QOp::Jmp, {}, {}, j(10)},         // 15
           {QOp::Ret},                        // 16
       }},
      {3,
       1,
       {
           {QOp::Enter, s(3)},                // 0
           {QOp::Assign, c(0), {}, s(6)},     // 1: k = 0
           {QOp::JLt, s(6), s(5), j(4)},      // 2: if k < n goto 4
           {QOp::Jmp, {}, {}, j(11)},         // 3: goto 11
           {QOp::Add, s(4), s(6), t(0)},      // 4: ptr = p + k
           {QOp::LoadInd, t(0), {}, t(1)},    // 5: old = *ptr
           {QOp::Add, s(6), c(1), t(2)},      // 6: delta = k + 1
           {QOp::Add, t(1), t(2), t(3)},      // 7: val = old + delta
           {QOp::StoreInd, t(0), t(3)},       // 8: *ptr = val
           {QOp::Add, s(6), c(1), s(6)},      // 9: k = k + 1
           {QOp::Jmp, {}, {}, j(2)},          // 10
           {QOp::Ret},                        // 11
       }},
  };

  const char* expected_ir =
      "proc bump main\n"
      "param p\n"
      "param n\n"
      "local k\n"
      "1 1 := 0 - k\n"
      "2 1 j< k n 4\n"
      "3 1 j - - 11\n"
      "4 1 + p k %t0\n"
      "5 1 loadind %t0 - %t1\n"
      "6 1 + k 1 %t2\n"
      "7 1 + %t1 %t2 %t3\n"
      "8 1 storeind %t0 %t3 -\n"
      "9 1 + k 1 k\n"
      "10 1 j - - 2\n"
      "11 1 ret - - -\n"
      "end\n"
      "proc main -\n"
      "local a 4\n"
      "local i\n"
      "12 1 storeidx a 0 3\n"
      "13 1 storeidx a 1 7\n"
      "14 1 storeidx a 2 11\n"
      "15 1 storeidx a 3 15\n"
      "16 1 addr a - %t0\n"
      "17 1 param %t0 - -\n"
      "18 1 param 4 - -\n"
      "19 1 call bump 2 -\n"
      "20 1 := 0 - i\n"
      "21 1 j< i 4 23\n"
      "22 1 j - - 27\n"
      "23 1 loadidx a i %t1\n"
      "24 1 write %t1 - -\n"
      "25 1 + i 1 i\n"
      "26 1 j - - 21\n"
      "27 1 ret - - -\n"
      "end\n";

  for (bool opt_flag : {false, true}) {
    const auto pg_mod = compile_module(m, {}, opt_flag);
    std::istringstream ir_stream(expected_ir);
    const auto pg_ir = compile_ir(ir_stream, opt_flag);
    check_code_matches(pg_mod, pg_ir);
    for (bool display : {false, true}) {
      const auto out_mod = run_vm(pg_mod, display);
      const auto out_ir = run_vm(pg_ir, display);
      const std::vector<int> want{4, 9, 14, 19};
      CHECK(out_mod == want);
      CHECK(out_mod == out_ir);
    }
  }

  // 同时对拍 examples/backend/references.ir 等价的混合场景（标量取址、数组读写、返回值调用）。
  Module ref_mod;
  ref_mod.symbols = {
      make_sym(0, "main", SymKind::Proc, -1, 0, kNoSym),
      make_sym(1, "x", SymKind::Var, 0, 3, 0),
      make_array(2, "a", 0, 4, 3, 0, 1),
      make_sym(3, "inc", SymKind::Proc, 0, 0, 0),
      make_sym(4, "pointer", SymKind::RefParam, 1, 3, 3),
      make_sym(5, "twice", SymKind::Func, 0, 0, 0),
      make_sym(6, "value", SymKind::Param, 1, 3, 5),
  };
  ref_mod.symbols[3].params = {4};
  ref_mod.symbols[5].params = {6};
  ref_mod.functions = {
      {0,
       0,
       {
           {QOp::Enter, s(0)},
           {QOp::Assign, c(9), {}, s(1)},
           {QOp::AddrOf, s(1), {}, t(0)},
           {QOp::Param, t(0)},
           {QOp::Call, s(3), c(1)},
           {QOp::Param, s(1)},
           {QOp::Call, s(5), c(1), t(1)},
           {QOp::StoreIdx, s(2), c(2), t(1)},
           {QOp::LoadIdx, s(2), c(2), t(2)},
           {QOp::Write, t(2)},
           {QOp::Ret},
       }},
      {3,
       1,
       {
           {QOp::Enter, s(3)},
           {QOp::LoadInd, s(4), {}, t(0)},
           {QOp::Add, t(0), c(1), t(1)},
           {QOp::StoreInd, s(4), t(1)},
           {QOp::Ret},
       }},
      {5,
       1,
       {
           {QOp::Enter, s(5)},
           {QOp::Mul, s(6), c(2), t(0)},
           {QOp::RetVal, t(0)},
           {QOp::Ret},
       }},
  };
  const char* ref_ir =
      "proc inc main\n"
      "param pointer\n"
      "1 2 loadind pointer - %old\n"
      "2 2 + %old 1 %new\n"
      "3 2 storeind pointer %new -\n"
      "4 3 ret - - -\n"
      "end\n"
      "proc twice main\n"
      "param value\n"
      "5 5 * value 2 %product\n"
      "6 5 retval %product - -\n"
      "7 6 ret - - -\n"
      "end\n"
      "proc main -\n"
      "local x\n"
      "local a 3\n"
      "8 8 := 9 - x\n"
      "9 9 addr x - %px\n"
      "10 9 param %px - -\n"
      "11 9 call inc 1 -\n"
      "12 10 param x - -\n"
      "13 10 call twice 1 %result\n"
      "14 11 storeidx a 2 %result\n"
      "15 12 loadidx a 2 %readback\n"
      "16 12 write %readback - -\n"
      "17 13 ret - - -\n"
      "end\n";
  const auto pg_ref_mod = compile_module(ref_mod);
  std::istringstream ref_stream(ref_ir);
  const auto pg_ref_ir = compile_ir(ref_stream);
  check_code_matches(pg_ref_mod, pg_ref_ir);
  CHECK(run_vm(pg_ref_mod) == std::vector<int>{20});
  CHECK(run_vm(pg_ref_ir) == std::vector<int>{20});
}

TEST_CASE("扩展四元式：带返回值的递归函数 gcd 与 fact 实跑 VM 并与 .ir 对拍") {
  const auto c = V::constant;
  const auto s = V::sym;
  const auto t = V::temp;
  const auto j = V::quad_index;

  // 递归 gcd(u, v)：if v == 0 return u; else return gcd(v, u mod v);
  // 实跑 gcd(12, 18) -> 6、gcd(7, 5) -> 1。
  {
    Module m;
    m.symbols = {
        make_sym(0, "main", SymKind::Proc, -1, 0, kNoSym),
        make_sym(1, "gcd", SymKind::Func, 0, 0, 0),
        make_sym(2, "u", SymKind::Param, 1, 3, 1),
        make_sym(3, "v", SymKind::Param, 1, 4, 1),
    };
    m.symbols[1].params = {2, 3};
    m.functions = {
        {0,
         0,
         {
             {QOp::Enter, s(0)},
             {QOp::Param, c(12)},
             {QOp::Param, c(18)},
             {QOp::Call, s(1), c(2), t(0)},
             {QOp::Write, t(0)},
             {QOp::Param, c(7)},
             {QOp::Param, c(5)},
             {QOp::Call, s(1), c(2), t(1)},
             {QOp::Write, t(1)},
             {QOp::Ret},
         }},
        {1,
         1,
         {
             {QOp::Enter, s(1)},              // 0
             {QOp::JEq, s(3), c(0), j(3)},    // 1: if v == 0 goto 3
             {QOp::Jmp, {}, {}, j(5)},        // 2: goto 5
             {QOp::RetVal, s(2)},             // 3: retval u
             {QOp::Ret},                      // 4: ret
             {QOp::Mod, s(2), s(3), t(0)},    // 5: t0 = u mod v
             {QOp::Param, s(3)},              // 6: param v
             {QOp::Param, t(0)},              // 7: param t0
             {QOp::Call, s(1), c(2), t(1)},   // 8: t1 = gcd(v, t0)
             {QOp::RetVal, t(1)},             // 9: retval t1
             {QOp::Ret},                      // 10: ret
         }},
    };

    const char* gcd_ir =
        "proc gcd main\n"
        "param u\n"
        "param v\n"
        "1 1 j= v 0 3\n"
        "2 1 j - - 5\n"
        "3 1 retval u - -\n"
        "4 1 ret - - -\n"
        "5 1 mod u v %t0\n"
        "6 1 param v - -\n"
        "7 1 param %t0 - -\n"
        "8 1 call gcd 2 %t1\n"
        "9 1 retval %t1 - -\n"
        "10 1 ret - - -\n"
        "end\n"
        "proc main -\n"
        "11 1 param 12 - -\n"
        "12 1 param 18 - -\n"
        "13 1 call gcd 2 %t0\n"
        "14 1 write %t0 - -\n"
        "15 1 param 7 - -\n"
        "16 1 param 5 - -\n"
        "17 1 call gcd 2 %t1\n"
        "18 1 write %t1 - -\n"
        "19 1 ret - - -\n"
        "end\n";

    for (bool opt_flag : {false, true}) {
      const auto pg_mod = compile_module(m, {}, opt_flag);
      std::istringstream ir_stream(gcd_ir);
      const auto pg_ir = compile_ir(ir_stream, opt_flag);
      check_code_matches(pg_mod, pg_ir);
      for (bool display : {false, true}) {
        const auto out_mod = run_vm(pg_mod, display);
        const auto out_ir = run_vm(pg_ir, display);
        const std::vector<int> want{6, 1};
        CHECK(out_mod == want);
        CHECK(out_mod == out_ir);
      }
    }
  }

  // 递归阶乘 fact(n)：if n <= 1 return 1; else return n * fact(n - 1);
  // 实跑 fact(5) -> 120。
  {
    Module m;
    m.symbols = {
        make_sym(0, "main", SymKind::Proc, -1, 0, kNoSym),
        make_sym(1, "fact", SymKind::Func, 0, 0, 0),
        make_sym(2, "n", SymKind::Param, 1, 3, 1),
    };
    m.symbols[1].params = {2};
    m.functions = {
        {0,
         0,
         {
             {QOp::Enter, s(0)},
             {QOp::Param, c(5)},
             {QOp::Call, s(1), c(1), t(0)},
             {QOp::Write, t(0)},
             {QOp::Ret},
         }},
        {1,
         1,
         {
             {QOp::Enter, s(1)},              // 0
             {QOp::JLe, s(2), c(1), j(3)},    // 1: if n <= 1 goto 3
             {QOp::Jmp, {}, {}, j(5)},        // 2: goto 5
             {QOp::RetVal, c(1)},             // 3: retval 1
             {QOp::Ret},                      // 4: ret
             {QOp::Sub, s(2), c(1), t(0)},    // 5: t0 = n - 1
             {QOp::Param, t(0)},              // 6: param t0
             {QOp::Call, s(1), c(1), t(1)},   // 7: t1 = fact(t0)
             {QOp::Mul, s(2), t(1), t(2)},    // 8: t2 = n * t1
             {QOp::RetVal, t(2)},             // 9: retval t2
             {QOp::Ret},                      // 10: ret
         }},
    };

    const char* fact_ir =
        "proc fact main\n"
        "param n\n"
        "1 1 j<= n 1 3\n"
        "2 1 j - - 5\n"
        "3 1 retval 1 - -\n"
        "4 1 ret - - -\n"
        "5 1 - n 1 %t0\n"
        "6 1 param %t0 - -\n"
        "7 1 call fact 1 %t1\n"
        "8 1 * n %t1 %t2\n"
        "9 1 retval %t2 - -\n"
        "10 1 ret - - -\n"
        "end\n"
        "proc main -\n"
        "11 1 param 5 - -\n"
        "12 1 call fact 1 %t0\n"
        "13 1 write %t0 - -\n"
        "14 1 ret - - -\n"
        "end\n";

    for (bool opt_flag : {false, true}) {
      const auto pg_mod = compile_module(m, {}, opt_flag);
      std::istringstream ir_stream(fact_ir);
      const auto pg_ir = compile_ir(ir_stream, opt_flag);
      check_code_matches(pg_mod, pg_ir);
      for (bool display : {false, true}) {
        const auto out_mod = run_vm(pg_mod, display);
        const auto out_ir = run_vm(pg_ir, display);
        CHECK(out_mod == std::vector<int>{120});
        CHECK(out_mod == out_ir);
      }
    }
  }
}

TEST_CASE("扩展四元式：C 优化器保守跳过、use_def 精确标注、ir_json 导出与 forms 报错") {
  const auto c = V::constant;
  const auto s = V::sym;
  const auto t = V::temp;

  Module m;
  m.symbols = {
      make_sym(0, "main", SymKind::Proc, -1, 0, kNoSym),
      make_array(1, "a", 0, 3, 4, 0, 1),
      make_sym(2, "x", SymKind::Var, 0, 7, 0),
      make_sym(3, "helper", SymKind::Func, 0, 0, 0),
      make_sym(4, "p", SymKind::RefParam, 1, 3, 3),
  };
  m.symbols[3].params = {4};
  m.functions = {
      {0,
       0,
       {
           {QOp::Enter, s(0)},
           {QOp::Add, c(1), c(2), t(0)},      // 若未跳过会被常量折叠
           {QOp::StoreIdx, s(1), c(0), t(0)}, // 扩展操作
           {QOp::AddrOf, s(1), {}, t(1)},
           {QOp::Param, t(1)},
           {QOp::Call, s(3), c(1), t(2)},     // 带返回值 Call
           {QOp::LoadIdx, s(1), c(0), t(3)},
           {QOp::Add, t(2), t(3), s(2)},
           {QOp::Write, s(2)},
           {QOp::Ret},
       }},
      {3,
       1,
       {
           {QOp::Enter, s(3)},
           {QOp::LoadInd, s(4), {}, t(0)},
           {QOp::Add, t(0), c(10), t(1)},
           {QOp::StoreInd, s(4), t(1)},
           {QOp::RetVal, t(1)},
           {QOp::Ret},
       }},
  };

  // 1. 优化器 -O1 / -O2 保守跳过含扩展操作的函数且不崩溃，并记录 Missed 备注。
  for (int level : {1, 2}) {
    Module copy = m;
    std::vector<opt::Remark> remarks;
    const auto stats = opt::optimize(copy, level, &remarks);
    CHECK(module_code_equal(copy, m));
    CHECK_EQ(stats.quads_before, stats.quads_after);
    std::size_t missed_count = 0;
    for (const auto& r : remarks) {
      if (r.kind == opt::RemarkKind::Missed && r.message.find("保守跳过优化") != std::string::npos) {
        ++missed_count;
      }
    }
    CHECK_EQ(missed_count, std::size_t{2});
    // 优化后仍可正常编译实跑：a[0] 初始 3 -> helper 加 10 写回 13 并返回 13 -> 13 + 13 = 26。
    CHECK(run_vm(compile_module(copy)) == std::vector<int>{26});
  }

  // 2. 验证 use_def 对 6 个新操作及带结果 Call 的精确读写标注。
  {
    const auto& main_fn = m.functions[0];
    const auto& helper_fn = m.functions[1];
    const auto ud_storeidx = opt::use_def(m, main_fn, Quad{QOp::StoreIdx, s(1), s(2), t(0)});
    CHECK(ud_storeidx.use.count(opt::Var{false, 2}) == 1);
    CHECK(ud_storeidx.use.count(opt::Var{true, 0}) == 1);
    CHECK(!ud_storeidx.def.has_value());

    const auto ud_loadidx = opt::use_def(m, main_fn, Quad{QOp::LoadIdx, s(1), s(2), t(3)});
    CHECK(ud_loadidx.use.count(opt::Var{false, 2}) == 1);
    CHECK(ud_loadidx.def.has_value());
    CHECK(*ud_loadidx.def == (opt::Var{true, 3}));

    const auto ud_addrof = opt::use_def(m, main_fn, Quad{QOp::AddrOf, s(1), {}, t(1)});
    CHECK(ud_addrof.use.empty());
    CHECK(ud_addrof.def.has_value());
    CHECK(*ud_addrof.def == (opt::Var{true, 1}));

    const auto ud_call = opt::use_def(m, main_fn, Quad{QOp::Call, s(3), c(1), t(2)});
    CHECK(ud_call.def.has_value());
    CHECK(*ud_call.def == (opt::Var{true, 2}));
    CHECK(ud_call.use.count(opt::Var{false, 2}) == 1);

    const auto ud_loadind = opt::use_def(m, helper_fn, Quad{QOp::LoadInd, s(4), {}, t(0)});
    CHECK(ud_loadind.use.count(opt::Var{false, 4}) == 1);
    CHECK(ud_loadind.def.has_value());
    CHECK(*ud_loadind.def == (opt::Var{true, 0}));

    const auto ud_storeind = opt::use_def(m, helper_fn, Quad{QOp::StoreInd, s(4), t(1)});
    CHECK(ud_storeind.use.count(opt::Var{false, 4}) == 1);
    CHECK(ud_storeind.use.count(opt::Var{true, 1}) == 1);
    CHECK(!ud_storeind.def.has_value());

    const auto ud_retval = opt::use_def(m, helper_fn, Quad{QOp::RetVal, t(1)});
    CHECK(ud_retval.use.count(opt::Var{true, 1}) == 1);
    CHECK(!ud_retval.def.has_value());
  }

  // 3. 验证 ir::quad_json 可正常导出含全部 6 个新操作的 Module。
  {
    const auto json = ir::quad_json(m);
    CHECK(json.find("\"op\":24") != std::string::npos);
    CHECK(json.find("\"op\":25") != std::string::npos);
    CHECK(json.find("\"op\":26") != std::string::npos);
    CHECK(json.find("\"op\":27") != std::string::npos);
    CHECK(json.find("\"op\":28") != std::string::npos);
    CHECK(json.find("\"op\":29") != std::string::npos);
  }

  // 4. 验证 forms 对 6 个新操作及带结果 Call 均明确抛出错误，不静默输出错误结果。
  auto expect_forms_rejected = [](const Module& target) {
    bool t_err = false;
    bool i_err = false;
    bool p_err = false;
    try {
      (void)ir::to_triples(target);
    } catch (const std::invalid_argument& e) {
      t_err = std::string(e.what()).find("仅支持 PL/0 基础四元式") != std::string::npos;
    }
    try {
      (void)ir::to_indirect(target);
    } catch (const std::invalid_argument& e) {
      i_err = std::string(e.what()).find("仅支持 PL/0 基础四元式") != std::string::npos;
    }
    try {
      (void)ir::to_postfix(target);
    } catch (const std::invalid_argument& e) {
      p_err = std::string(e.what()).find("仅支持 PL/0 基础四元式") != std::string::npos;
    }
    CHECK(t_err);
    CHECK(i_err);
    CHECK(p_err);
  };
  expect_forms_rejected(m);

  // 单独仅含带结果 Call（不含 6 个新操作）的函数也必须被 forms 拒绝、被 opt 保守跳过。
  {
    Module call_res;
    call_res.symbols = {
        make_sym(0, "main", SymKind::Proc, -1, 0, kNoSym),
        make_sym(1, "f", SymKind::Func, 0, 0, 0),
    };
    call_res.functions = {
        {0, 0, {{QOp::Enter, s(0)}, {QOp::Call, s(1), c(0), t(0)}, {QOp::Write, t(0)}, {QOp::Ret}}},
        {1, 1, {{QOp::Enter, s(1)}, {QOp::Ret}}},
    };
    expect_forms_rejected(call_res);

    std::vector<opt::Remark> remarks;
    Module copy = call_res;
    (void)opt::optimize(copy, 2, &remarks);
    CHECK(module_code_equal(copy, call_res));
    const bool has_missed = std::any_of(remarks.begin(), remarks.end(), [](const opt::Remark& r) {
      return r.kind == opt::RemarkKind::Missed && r.proc == 0 &&
             r.message.find("保守跳过优化") != std::string::npos;
    });
    CHECK(has_missed);
  }
}

}  // namespace
