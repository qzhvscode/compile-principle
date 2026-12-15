#include "module.hpp"

#include <algorithm>
#include <limits>
#include <sstream>
#include <stdexcept>

#include "../explain/prov_registry.hpp"
#include "backend.hpp"

namespace pl0::backend {
namespace {
using Kind = Operand::Kind;
using std::string;
struct Origin {
  ProvId prov;
  int line;
};
[[noreturn]] void invalid(const string& message) {
  throw std::invalid_argument("四元式模块：" + message);
}
int int32(std::int64_t value) {
  if (value < INT32_MIN || value > INT32_MAX) invalid("整数超出 32 位");
  return static_cast<int>(value);
}
string proc_key(SymId id) {
  return string{"p"} + std::to_string(id);
}
string var_key(SymId id) {
  return string{"v"} + std::to_string(id);
}
const char* quad_name(QOp op) {
  switch (op) {
    case QOp::Add: return "+";
    case QOp::Sub: return "-";
    case QOp::Mul: return "*";
    case QOp::Div: return "/";
    case QOp::Mod: return "mod";
    case QOp::Neg: return "neg";
    case QOp::Odd: return "odd";
    case QOp::Assign: return ":=";
    case QOp::Jmp: return "j";
    case QOp::Jz: return "j=";
    case QOp::JEq: return "j=";
    case QOp::JNe: return "j<>";
    case QOp::JLt: return "j<";
    case QOp::JLe: return "j<=";
    case QOp::JGt: return "j>";
    case QOp::JGe: return "j>=";
    case QOp::Param: return "param";
    case QOp::Call: return "call";
    case QOp::Ret: return "ret";
    case QOp::Read: return "read";
    case QOp::Write: return "write";
    case QOp::RetVal: return "retval";
    case QOp::LoadIdx: return "loadidx";
    case QOp::StoreIdx: return "storeidx";
    case QOp::AddrOf: return "addr";
    case QOp::LoadInd: return "loadind";
    case QOp::StoreInd: return "storeind";
    default: invalid("该操作没有对应指令");
  }
}
bool addressable_kind(SymKind kind) {
  return kind == SymKind::Var || kind == SymKind::Param || kind == SymKind::RefParam ||
         kind == SymKind::Array;
}
bool writable_scalar_kind(SymKind kind) {
  return kind == SymKind::Var || kind == SymKind::Param || kind == SymKind::RefParam;
}
int slot_width(const Symbol& s) {
  if (s.kind != SymKind::Array) return 1;
  if (s.array.dimensions.size() != 1) invalid("仅支持一维数组：" + s.name);
  const auto& dim = s.array.dimensions.front();
  if (dim.lower != 0 || dim.upper < dim.lower)
    invalid("数组维度必须为 0 起非空一维范围：" + s.name);
  if (s.array.element_size != 0 && s.array.element_size != 1)
    invalid("数组元素大小仅支持 1 个栈单元：" + s.name);
  const std::int64_t count = static_cast<std::int64_t>(dim.upper) - dim.lower + 1;
  if (count < 1 || count > 1000000) invalid("数组长度超出帧限额：" + s.name);
  return static_cast<int>(count);
}
}  // namespace

Program compile_module(const Module& module, const ModuleLayout& layout, bool optimize,
                       std::istream* rules, explain::ProvRegistry* registry) {
  if (module.functions.empty() || module.functions.front().proc != 0 ||
      module.functions.front().level != 0)
    invalid("首个函数应是主程序");
  auto symbol = [&](std::int64_t id) -> const Symbol& {
    if (id < 0 || static_cast<std::uint64_t>(id) >= module.symbols.size()) invalid("无效符号编号");
    const auto& s = module.symbols[static_cast<size_t>(id)];
    if (s.id != id) invalid("符号编号与下标不符");
    return s;
  };
  std::map<SymId, const Function*> functions;
  std::map<string, string> names;
  for (const auto& f : module.functions) {
    if (!functions.emplace(f.proc, &f).second) invalid("重复过程");
    names[proc_key(f.proc)] = module.symbols.empty() ? "main" : symbol(f.proc).name;
    if (!f.proc) continue;
    const auto& s = symbol(f.proc);
    if (s.kind != SymKind::Proc && s.kind != SymKind::Func) invalid("过程编号未指向过程符号");
    for (SymId param : s.params) {
      const auto& arg = symbol(param);
      if (arg.kind != SymKind::Param && arg.kind != SymKind::RefParam) invalid("形参符号类型错误");
      if (arg.scope != f.proc) invalid("形参归属冲突");
    }
  }
  auto owner = [&](const Symbol& s) -> SymId {
    if (!functions.count(s.scope) || functions.at(s.scope)->level != s.level)
      invalid("符号归属与层级不符：" + s.name);
    return s.scope;
  };
  std::map<SymId, std::map<int, const Symbol*>> frames;
  for (const auto& s : module.symbols) {
    if (!addressable_kind(s.kind)) continue;
    const int width = slot_width(s);
    if (s.offset < kFirstLocal || s.offset >= 1000000 || width > 1000000 - s.offset ||
        !frames[owner(s)].emplace(s.offset, &s).second)
      invalid("帧偏移无效或重复：" + s.name);
    names[var_key(s.id)] = s.name;
  }
  std::ostringstream text;
  std::vector<Origin> origins;
  for (const auto& f : module.functions) {
    SymId parent = 0;
    int minimum_size = kFirstLocal;
    if (!module.symbols.empty()) {
      const auto& s = symbol(f.proc);
      if (f.proc) {
        parent = owner(s);
        if (f.level < 1 || f.level - 1 != s.level) invalid("过程词法层错误：" + s.name);
      }
      minimum_size = std::max(minimum_size, s.frame_size);
      if (minimum_size > 1000000) invalid("过程帧过大");
    }
    text << "proc " << proc_key(f.proc) << ' ' << (f.proc ? proc_key(parent) : "-") << '\n';
    const auto& slots = frames[f.proc];
    int offset = kFirstLocal;
    for (const auto& [at, s] : slots) {
      if (at < offset) invalid("帧偏移重叠：" + s->name);
      // 数组形参复用 SymKind::RefParam，后端按 1 槽指针参数（param）接收基址。
      const bool param = s->kind == SymKind::Param || s->kind == SymKind::RefParam;
      if (param) {
        if (!f.proc) invalid("主程序不能有形参");
        if (at != offset) invalid("形参必须连续位于帧起始位置：" + s->name);
        const auto& params = symbol(f.proc).params;
        const auto i = static_cast<size_t>(at - kFirstLocal);
        if (i >= params.size() || params[i] != s->id) invalid("形参偏移与顺序不符");
      } else if (at > offset) {
        text << "local _pad" << offset << ' ' << at - offset << '\n';
      }
      const int width = slot_width(*s);
      if (param)
        text << "param " << var_key(s->id) << '\n';
      else if (s->kind == SymKind::Array)
        text << "local " << var_key(s->id) << ' ' << width << '\n';
      else
        text << "local " << var_key(s->id) << '\n';
      offset = at + width;
    }
    if (minimum_size > offset)
      text << "local _pad" << offset << ' ' << minimum_size - offset << '\n';

    // 把每个标号绑定到其后第一条可执行四元式，多个标号可以指向同一位置。
    std::map<std::int64_t, size_t> labels;
    std::vector<size_t> executable(f.code.size());
    size_t next = f.code.size();
    auto marker = [](QOp op) { return op == QOp::Label || op == QOp::Nop || op == QOp::Enter; };
    for (size_t i = f.code.size(); i-- > 0;) {
      const auto& q = f.code[i];
      if (q.op == QOp::Label) {
        if (q.res.kind != Kind::Label || !labels.emplace(q.res.value, next).second)
          invalid("无效或重复的标号");
      } else if (!marker(q.op))
        next = i;
      executable[i] = next;
    }
    if (origins.size() > static_cast<size_t>(INT32_MAX) ||
        f.code.size() > static_cast<size_t>(INT32_MAX) - origins.size())
      invalid("四元式过多");
    int base = static_cast<int>(origins.size());
    auto operand = [&](const Operand& value) -> string {
      switch (value.kind) {
        case Kind::None: return "-";
        case Kind::Const: return std::to_string(int32(value.value));
        case Kind::Temp: return "%t" + std::to_string(value.value);
        case Kind::QuadIndex: {
          if (value.value < 0 || static_cast<std::uint64_t>(value.value) >= f.code.size())
            invalid("跳转下标超出本函数");
          const size_t target = executable[static_cast<size_t>(value.value)];
          if (target == f.code.size()) invalid("跳转下标无可执行目标");
          return std::to_string(base + static_cast<int>(target));
        }
        case Kind::Label: {
          auto it = labels.find(value.value);
          if (it == labels.end() || it->second == f.code.size()) invalid("跳转标号无可执行目标");
          return std::to_string(base + static_cast<int>(it->second));
        }
        case Kind::Sym: {
          const auto& s = symbol(value.value);
          if (s.kind == SymKind::Const) return std::to_string(int32(s.value));
          if (s.kind == SymKind::Proc || s.kind == SymKind::Func) return proc_key(s.id);
          return var_key(s.id);
        }
      }
      invalid("未知操作数");
    };
    auto require_writable_target = [&](const Operand& target, const char* context) {
      if (target.kind == Kind::Temp) return;
      if (target.kind == Kind::Sym && writable_scalar_kind(symbol(target.value).kind)) return;
      invalid(string(context) + "结果目标必须是临时量或可写标量符号");
    };
    for (const auto& q : f.code) {
      const int id = static_cast<int>(origins.size());
      auto source = layout.sources.find(q.prov);
      const int line = source == layout.sources.end() ? 0 : int32(source->second.begin.line);
      origins.push_back({q.prov, line});
      if (marker(q.op)) continue;
      if (q.op == QOp::RetVal) {
        if (!f.proc) invalid("主程序不能使用 RetVal");
        if (q.a1.kind == Kind::None || q.a2.kind != Kind::None || q.res.kind != Kind::None)
          invalid("RetVal 操作数格式错误");
      } else if (q.op == QOp::LoadIdx) {
        if (q.a1.kind != Kind::Sym || symbol(q.a1.value).kind != SymKind::Array)
          invalid("LoadIdx 的首个操作数必须是 Array 符号");
        if (q.a2.kind == Kind::None) invalid("LoadIdx 缺少下标操作数");
        require_writable_target(q.res, "LoadIdx ");
      } else if (q.op == QOp::StoreIdx) {
        if (q.a1.kind != Kind::Sym || symbol(q.a1.value).kind != SymKind::Array)
          invalid("StoreIdx 的首个操作数必须是 Array 符号");
        if (q.a2.kind == Kind::None || q.res.kind == Kind::None)
          invalid("StoreIdx 缺少下标或写入值操作数");
      } else if (q.op == QOp::AddrOf) {
        if (q.a1.kind != Kind::Sym || !addressable_kind(symbol(q.a1.value).kind))
          invalid("AddrOf 的操作数必须是可寻址符号");
        if (q.a2.kind != Kind::None) invalid("AddrOf 不接受第二操作数");
        require_writable_target(q.res, "AddrOf ");
      } else if (q.op == QOp::LoadInd) {
        if (q.a1.kind == Kind::None || q.a2.kind != Kind::None) invalid("LoadInd 操作数格式错误");
        require_writable_target(q.res, "LoadInd ");
      } else if (q.op == QOp::StoreInd) {
        if (q.a1.kind == Kind::None || q.a2.kind == Kind::None || q.res.kind != Kind::None)
          invalid("StoreInd 操作数格式错误");
      } else if (q.op == QOp::Call && q.res.kind != Kind::None) {
        require_writable_target(q.res, "带返回值 Call ");
      }
      text << id << ' ' << std::max(1, line) << ' ' << quad_name(q.op) << ' ' << operand(q.a1)
           << ' ' << (q.op == QOp::Jz ? "0" : operand(q.a2)) << ' ' << operand(q.res) << '\n';
    }
    text << "end\n";
  }
  std::istringstream input(text.str());
  auto program = compile_ir(input, optimize, rules);
  for (auto& ins : program.code) {
    if (ins.quad >= 0) {
      const auto& origin = origins.at(static_cast<size_t>(ins.quad));
      ins.prov = origin.prov;
      ins.line = origin.line;
      if (registry && origin.prov != kNoProv) {
        const auto range = registry->source_of(origin.prov);
        if (!ins.line && range) ins.line = int32(range->begin.line);
        ins.prov = registry->add(Stage::PCode, range, std::span(&origin.prov, 1));
      }
    } else
      ins.line = 0;
  }
  for (auto& f : program.procs) {
    f.name = names.at(f.name);
    std::erase_if(f.slots, [](const Slot& s) { return s.name.starts_with("_pad"); });
    for (auto& v : f.slots)
      if (names.count(v.name)) v.name = names.at(v.name);
  }
  return program;
}
}  // namespace pl0::backend
