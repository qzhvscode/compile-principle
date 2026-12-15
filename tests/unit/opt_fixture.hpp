/*
 * 程序名：opt_fixture.hpp
 * 所属模块：代码优化——单元测试（C 负责）
 * 功能：优化单元测试共用的小工具：手写符号表、写四元式用的简写、交给 D 的后端和 VM 实际运行、
 *       列出四元式、查备注。test_opt.cpp（局部优化）、test_licm.cpp（代码外提）、
 *       test_iv.cpp（强度削弱、删除归纳变量）都用它。
 * 主要内容：make_symbol / variable / procedure  造符号表的项
 *           c、s、t、j                          写四元式用的简写
 *           run / execute                       在 VM 上运行，返回输出（和是否出错）
 *           optimized                           按某个级别优化后的副本
 *           listing / has_remark                列出四元式、查有没有某条备注
 *           check_all_levels                    检查三个优化级别的输出都等于期望
 * 作者：刘通良（C）    日期：2026-12-14
 *
 * 说明：头文件里定义的函数前面都加了 inline，因为这个头文件会被三个 .cpp 包含，
 * 不加的话链接时会报“函数重复定义”。
 */
#pragma once

#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "../../src/backend/module.hpp"
#include "../../src/opt/quad_util.hpp"
#include "../../src/vm/vm.hpp"
#include "check.hpp"
#include "pl0/opt.hpp"

namespace opt_fixture {

using namespace pl0;
using namespace pl0::opt;

// ---------- 造符号表 ----------

inline Symbol make_symbol(SymId id, const std::string& name, SymKind kind, int level, int offset,
                          SymId scope) {
  Symbol sym;
  sym.id = id;
  sym.name = name;
  sym.kind = kind;
  sym.level = level;
  sym.offset = offset;
  sym.scope = scope;
  return sym;
}

// 主程序（0 号符号）
inline Symbol main_symbol(const std::string& name) {
  return make_symbol(0, name, SymKind::Proc, -1, 0, kNoSym);
}

// 变量：level 是层次，offset 是在活动记录里的位置，scope 是所属过程的符号号
inline Symbol variable(SymId id, const std::string& name, int level, int offset, SymId scope = 0) {
  return make_symbol(id, name, SymKind::Var, level, offset, scope);
}

inline Symbol procedure(SymId id, const std::string& name, int level, SymId scope = 0) {
  return make_symbol(id, name, SymKind::Proc, level, 0, scope);
}

// ---------- 写四元式用的简写 ----------
// 例如 {QOp::Add, s(1), c(2), t(0)} 就是 (+, 1 号变量, 2, t0)

inline Operand c(long long value) { return Operand::constant(value); }      // 常数
inline Operand s(SymId id) { return Operand::sym(id); }                    // 符号表里的变量或过程
inline Operand t(long long n) { return Operand::temp(n); }                 // 临时量 tn
inline Operand j(std::uint32_t index) { return Operand::quad_index(index); }  // 跳转目标：第 index 条

// ---------- 运行 ----------

// 交给 D 的 compile_module 生成 P-code，在 VM 上跑完，返回输出。运行时错误抛 std::runtime_error。
inline std::vector<int> run(const Module& m, const std::string& input = "") {
  backend::Program program = backend::compile_module(m);
  std::istringstream in(input);
  backend::VM machine(program, in);
  while (!machine.halted()) machine.step();
  return machine.output;
}

// 按 level 优化 m 的一个副本（m 本身不变），remarks 不为空时收集备注
inline Module optimized(Module m, int level, std::vector<Remark>* remarks = nullptr) {
  optimize(m, level, remarks);
  return m;
}

// 第 fn 个过程的四元式，用 "; " 连起来
inline std::string listing(const Module& m, std::size_t fn = 0) {
  std::string out;
  const std::vector<Quad>& code = m.functions.at(fn).code;
  for (std::size_t i = 0; i < code.size(); i++) {
    if (!out.empty()) out += "; ";
    out += quad_text(m, code[i]);
  }
  return out;
}

// 有没有一条 pass、种类都对，内容里含 text 的备注
inline bool has_remark(const std::vector<Remark>& remarks, RemarkKind kind, const std::string& pass,
                       const std::string& text) {
  for (std::size_t i = 0; i < remarks.size(); i++) {
    const Remark& r = remarks[i];
    if (r.kind == kind && r.pass == pass && r.message.find(text) != std::string::npos) return true;
  }
  return false;
}

// 三个优化级别的输出都要等于 expected
inline void check_all_levels(const Module& m, const std::string& input,
                             const std::vector<int>& expected) {
  for (int level = 0; level <= 2; level++) {
    std::vector<int> output = run(optimized(m, level), input);
    if (output != expected) {
      std::string what = "-O" + std::to_string(level) + " 输入 \"" + input + "\" 的输出与期望不符";
      ::check::fail(__FILE__, __LINE__, what);
    }
  }
}

// 一次运行的结果：输出，以及是否以运行时错误结束、是否超过步数上限
struct Outcome {
  std::vector<int> output;
  bool trapped = false;
  bool timeout = false;
};

// 两次运行的结果是否完全一样
inline bool same_outcome(const Outcome& a, const Outcome& b) {
  return a.output == b.output && a.trapped == b.trapped && a.timeout == b.timeout;
}

// 和 run 一样，但运行时错误不抛出，而是记在结果里；超过 200 万步也停下来
inline Outcome execute(const Module& m, const std::string& input = "") {
  backend::Program program = backend::compile_module(m);
  std::istringstream in(input);
  backend::VM machine(program, in);
  Outcome o;
  try {
    int steps = 0;
    while (!machine.halted()) {
      if (steps > 2000000) {
        o.timeout = true;
        break;
      }
      machine.step();
      steps++;
    }
  } catch (const std::runtime_error&) {
    o.trapped = true;
  }
  o.output = machine.output;
  return o;
}

}  // namespace opt_fixture
