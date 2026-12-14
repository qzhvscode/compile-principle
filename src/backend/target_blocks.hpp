#pragma once
#include <array>
#include <map>
#include <ostream>
#include <set>
#include <stdexcept>

#include "program.hpp"
namespace pl0::backend::target {
// 两个目标共用一次指令选择。小段内的运算按栈式后缀顺序保存，段间显式跳转。
// native 函数 0..2 为宿主 I/O，3..5 为边界检查与线性内存读写。
struct Op {
  std::string name;
  int arg;
};
struct Block {
  int pc, yes = -1, no = -1;
  std::vector<Op> ops;
};
using Capture = std::pair<int, int>;  // 声明层、偏移
struct Function {
  Proc proc;
  int end;
  std::set<Capture> captures;
  std::vector<Block> blocks;
  int params() const { return 1 + int(captures.size()); }
};
struct Module {
  std::vector<Function> funcs;
  std::map<int, int> entries;
  int main = -1;
  bool initialJump = false;
};
constexpr int READ = 0, WRITE = 1, FAIL = 2, CHECK = 3, LOAD = 4, STORE = 5, FIRST_FN = 6;
constexpr int SP = 0, STEPS = 1, HOPS = 2, CALLS = 3, ARGS = 4, LINE = 5, PC = 6;
inline constexpr std::array<const char*, 7> globals = {"sp",       "steps", "hops", "calls",
                                                       "captures", "line",  "pc"};
inline void require(bool ok, const std::string& message) {
  if (!ok) throw std::runtime_error("目标代码生成失败：" + message);
}
inline bool usesFrame(std::string_view op) {
  return op == "LOD" || op == "STO" || op == "RED" || op == "LDA";
}
void emit_wasm(const Module&, std::ostream&, bool binary);
void emit_llvm(const Module&, std::ostream&);
}  // namespace pl0::backend::target
