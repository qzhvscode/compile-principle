#include "ir_json.hpp"

#include <locale>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace pl0::ir {
namespace {

std::string_view kind_name(Operand::Kind kind) {
  switch (kind) {
    case Operand::Kind::None: return "None";
    case Operand::Kind::Const: return "Const";
    case Operand::Kind::Sym: return "Sym";
    case Operand::Kind::Temp: return "Temp";
    case Operand::Kind::Label: return "Label";
    case Operand::Kind::QuadIndex: return "QuadIndex";
  }
  throw std::logic_error("无法导出未知操作数种类");
}

std::string_view patch_name(PatchOp op) {
  switch (op) {
    case PatchOp::MakeList: return "makelist";
    case PatchOp::Merge: return "merge";
    case PatchOp::Backpatch: return "backpatch";
  }
  throw std::logic_error("无法导出未知回填操作");
}

void write_operand(std::ostream& out, Operand operand) {
  out << "{\"kind\":\"" << kind_name(operand.kind)
      << "\",\"value\":" << (operand.kind == Operand::Kind::None ? 0 : operand.value) << '}';
}

void write_sites(std::ostream& out, std::span<const std::uint32_t> sites) {
  out << '[';
  for (std::size_t i = 0; i < sites.size(); ++i) {
    if (i != 0) out << ',';
    out << sites[i];
  }
  out << ']';
}

}  // namespace

// 契约 §10。输入 Module，按函数及四元式原有顺序写出 quad 数组。
// Function 目前没有独立登记号，输出 0；每条四元式保留自己的溯源编号。
std::string quad_json(const Module& module) {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << '[';
  for (std::size_t i = 0; i < module.functions.size(); ++i) {
    if (i != 0) out << ',';
    const auto& f = module.functions[i];
    out << "{\"proc\":" << f.proc << ",\"level\":" << f.level << ",\"prov\":" << kNoProv
        << ",\"code\":[";
    for (std::size_t j = 0; j < f.code.size(); ++j) {
      if (j != 0) out << ',';
      const auto& q = f.code[j];
      out << "{\"index\":" << j << ",\"op\":" << static_cast<unsigned>(q.op) << ",\"a1\":";
      write_operand(out, q.a1);
      out << ",\"a2\":";
      write_operand(out, q.a2);
      out << ",\"res\":";
      write_operand(out, q.res);
      out << ",\"prov\":" << q.prov << '}';
    }
    out << "]}";
  }
  out << ']';
  return out.str();
}

// 契约 §10、方案 §7.2。输入回填账本，输出保留原链和改写明细的 backpatch 数组。
std::string backpatch_json(std::span<const PatchEntry> ledger) {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << '[';
  for (std::size_t i = 0; i < ledger.size(); ++i) {
    if (i != 0) out << ',';
    const auto& event = ledger[i];
    out << "{\"seq\":" << event.seq << ",\"op\":\"" << patch_name(event.op)
        << "\",\"proc\":" << event.proc << ",\"prov\":" << event.prov << ",\"inputs\":[";
    for (std::size_t j = 0; j < event.inputs.size(); ++j) {
      if (j != 0) out << ',';
      write_sites(out, event.inputs[j]);
    }
    out << "],\"sites\":";
    write_sites(out, event.sites);
    out << ",\"target\":";
    if (event.target)
      out << *event.target;
    else
      out << "null";
    out << ",\"changes\":[";
    for (std::size_t j = 0; j < event.changes.size(); ++j) {
      if (j != 0) out << ',';
      const auto& change = event.changes[j];
      out << "{\"index\":" << change.index << ",\"before\":";
      write_operand(out, change.before);
      out << ",\"after\":";
      write_operand(out, change.after);
      out << '}';
    }
    out << "]}";
  }
  out << ']';
  return out.str();
}

}  // namespace pl0::ir
