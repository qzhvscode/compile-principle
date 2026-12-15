// 优化单元测试共用的小工具：手写符号表、交给 D 的后端和 VM 实际运行、列出四元式、查备注。
// test_opt.cpp（局部优化）、test_licm.cpp（代码外提）、test_iv.cpp（强度削弱、删除归纳变量）共用。负责人 C。
#pragma once

#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/backend/module.hpp"
#include "../../src/opt/quad_util.hpp"
#include "../../src/vm/vm.hpp"
#include "check.hpp"
#include "pl0/opt.hpp"

namespace opt_fixture {

using namespace pl0;
using namespace pl0::opt;

inline Symbol make_symbol(SymId id, std::string name, SymKind kind, int level, int offset,
                          SymId scope) {
  Symbol s;
  s.id = id;
  s.name = std::move(name);
  s.kind = kind;
  s.level = level;
  s.offset = offset;
  s.scope = scope;
  return s;
}
inline Symbol main_symbol(std::string name) {
  return make_symbol(0, std::move(name), SymKind::Proc, -1, 0, kNoSym);
}
inline Symbol variable(SymId id, std::string name, int level, int offset, SymId scope = 0) {
  return make_symbol(id, std::move(name), SymKind::Var, level, offset, scope);
}
inline Symbol procedure(SymId id, std::string name, int level, SymId scope = 0) {
  return make_symbol(id, std::move(name), SymKind::Proc, level, 0, scope);
}

/// 交给 D 的 compile_module 生成 P-code，在 VM 上跑完，返回输出。运行时错误抛 std::runtime_error。
inline std::vector<int> run(const Module& m, const std::string& input = {}) {
  const auto program = backend::compile_module(m);
  std::istringstream in(input);
  backend::VM machine(program, in);
  while (!machine.halted()) machine.step();
  return machine.output;
}

inline Module optimized(Module m, int level, std::vector<Remark>* remarks = nullptr) {
  optimize(m, level, remarks);
  return m;
}

/// 第 fn 个函数的四元式，用 "; " 连接。
inline std::string listing(const Module& m, std::size_t fn = 0) {
  std::string out;
  for (const Quad& q : m.functions.at(fn).code) {
    if (!out.empty()) out += "; ";
    out += quad_text(m, q);
  }
  return out;
}

inline bool has_remark(const std::vector<Remark>& remarks, RemarkKind kind, std::string_view pass,
                       std::string_view text) {
  for (const Remark& r : remarks)
    if (r.kind == kind && r.pass == pass && r.message.find(text) != std::string::npos) return true;
  return false;
}

/// 三个优化级别的输出都等于 expected。
inline void check_all_levels(const Module& m, const std::string& input,
                             const std::vector<int>& expected) {
  for (int level : {0, 1, 2}) {
    const auto output = run(optimized(m, level), input);
    if (output != expected) {
      std::ostringstream what;
      what << "-O" << level << " 输入 \"" << input << "\" 的输出与期望不符";
      ::check::fail(__FILE__, __LINE__, what.str());
    }
  }
}

/// 一次运行的结果：输出，以及是否以运行时错误结束、是否超过步数上限。
struct Outcome {
  std::vector<int> output;
  bool trapped = false;
  bool timeout = false;
  bool operator==(const Outcome&) const = default;
};

inline Outcome execute(const Module& m, const std::string& input = {}) {
  const auto program = backend::compile_module(m);
  std::istringstream in(input);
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

}  // namespace opt_fixture
