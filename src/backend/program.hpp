#pragma once
#include <stdexcept>
#include <vector>

#include "pl0/instr.hpp"
#include "pl0/prov.hpp"
namespace pl0::backend {
// 正常指令直接使用公共 (F,L,A)。BND 是数组扩展的内部边界检查，
// 仅在本模块扩展汇编中使用，公共 Op 的编号保持原有含义。
struct Instruction : pl0::Instr {
  int line = 0, quad = -1;
  ProvId prov = kNoProv;
  bool bounds = false;
  Instruction(pl0::Instr ins, int source_line = 0, int quad_id = -1)
      : pl0::Instr(ins), line(source_line), quad(quad_id) {}
  Instruction(std::string_view name, int levels = 0, int arg = 0, int source_line = 0,
              int quad_id = -1)
      : pl0::Instr{Op::LIT, levels, arg}, line(source_line), quad(quad_id), bounds(name == "BND") {
    if (bounds) return;
    for (int i = 0; i <= static_cast<int>(Op::STI); ++i) {
      const auto op = static_cast<Op>(i);
      if (op_name(op) == name) {
        f = op;
        return;
      }
    }
    throw std::runtime_error("未知指令 " + std::string(name));
  }
  std::string_view name() const { return bounds ? "BND" : op_name(f); }
};
struct Slot {
  int offset;
  std::string name;
};
struct Proc {
  int entry, level, size;
  std::string name;
  std::vector<Slot> slots;
};
struct Program {
  std::vector<Instruction> code;
  std::vector<Proc> procs;
};
}  // namespace pl0::backend
