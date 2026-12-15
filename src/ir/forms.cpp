#include "forms.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <tuple>

#include "../explain/json_text.hpp"

namespace pl0::ir {
namespace {

namespace json = explain::json_text;
using Q = QOp;
using K = Operand::Kind;
using F = FormArg::Kind;

bool relation(Q op) { return op >= Q::JEq && op <= Q::JGe; }
bool jump(Q op) { return relation(op) || op == Q::Jmp || op == Q::Jz; }
bool arithmetic(Q op) { return op >= Q::Add && op <= Q::Odd; }
bool extended(const Quad& quad) {
  return quad.op >= Q::RetVal || (quad.op == Q::Call && quad.res.kind != K::None);
}

void require_pl0_basic(const Function& fn) {
  for (const auto& quad : fn.code) {
    if (extended(quad)) {
      throw std::invalid_argument("当前多形态导出仅支持 PL/0 基础四元式");
    }
  }
}

std::string_view name(Q op) {
  constexpr std::string_view names[] = {
      "+",      "-",       "*",        "/",      "mod",     "neg",      "odd",    ":=",
      "j",      "=",       "<>",       "<",      "<=",      ">",        ">=",     "jf",
      "label",  "param",   "call",     "ret",    "enter",   "read",     "write",  "nop",
      "retval", "loadidx", "storeidx", "addr",   "loadind", "storeind"};
  const auto index = static_cast<std::size_t>(op);
  if (index >= std::size(names)) throw std::invalid_argument("未知四元式操作");
  return names[index];
}

std::string_view postfix_name(Q op) {
  constexpr std::string_view branches[] = {"j=", "j<>", "j<", "j<=", "j>", "j>="};
  if (relation(op)) return branches[static_cast<unsigned>(op) - static_cast<unsigned>(Q::JEq)];
  return name(op);
}

FormArg plain(Operand arg) {
  switch (arg.kind) {
    case K::None: return {};
    case K::Const:
    case K::Label: return {F::Const, arg.value};
    case K::Sym: return {F::Sym, arg.value};
    case K::QuadIndex: return {F::Target, arg.value};
    case K::Temp: break;
  }
  throw std::invalid_argument("临时量缺少定义");
}

std::size_t target(const Quad& quad, std::size_t size) {
  if (quad.res.kind != K::QuadIndex || quad.res.value < 0 ||
      static_cast<std::uint64_t>(quad.res.value) >= size) {
    throw std::invalid_argument("跳转目标超出四元式范围");
  }
  return static_cast<std::size_t>(quad.res.value);
}

std::vector<Triple> triples(const Function& fn) {
  require_pl0_basic(fn);
  std::vector<std::size_t> first;
  std::size_t index = 0;
  for (const auto& quad : fn.code) {
    first.push_back(index);
    index += relation(quad.op) ? 2 : 1;
  }
  std::vector<Triple> code;
  code.reserve(index);
  std::map<std::int64_t, std::size_t> definitions;
  const auto arg = [&](Operand operand) {
    if (operand.kind != K::Temp) return plain(operand);
    return FormArg{F::Ref, static_cast<std::int64_t>(definitions.at(operand.value))};
  };
  for (std::size_t i = 0; i < fn.code.size(); ++i) {
    const auto& q = fn.code[i];
    const auto branch = jump(q.op) ? FormArg{F::Target, static_cast<std::int64_t>(
        first[target(q, fn.code.size())])} : FormArg{};
    if (arithmetic(q.op) && q.res.kind != K::Temp) {
      throw std::invalid_argument("算术四元式缺少临时量结果");
    }
    const auto temp = q.res.kind == K::Temp ? std::optional{q.res.value} : std::nullopt;
    const auto op = name(q.op);
    if (relation(q.op)) {
      const auto compare = static_cast<std::int64_t>(code.size());
      code.push_back({op, {arg(q.a1), arg(q.a2)}, i, {}});
      code.push_back({"jt", {FormArg{F::Ref, compare}, branch}, i, {}});
    } else if (q.op == Q::Jmp) {
      code.push_back({op, {branch, {}}, i, {}});
    } else if (q.op == Q::Jz) {
      code.push_back({op, {arg(q.a1), branch}, i, {}});
    } else if (q.op == Q::Assign || q.op == Q::Read) {
      code.push_back({op, {arg(q.res), arg(q.a1)}, i, {}});
    } else if (q.op == Q::Label) {
      code.push_back({op, {arg(q.res), {}}, i, {}});
    } else {
      code.push_back({op, {arg(q.a1), arg(q.a2)}, i, temp});
    }
    if (temp) definitions[*temp] = code.size() - 1;
  }
  return code;
}

IndirectCode indirect(const Function& fn) {
  const auto direct = triples(fn);
  std::vector<bool> boundaries(fn.code.size());
  for (const auto& quad : fn.code) {
    if (jump(quad.op)) boundaries[target(quad, fn.code.size())] = true;
  }
  using Key = std::tuple<std::string_view, FormArg, FormArg>;
  std::map<Key, std::size_t> reusable;
  IndirectCode result;
  for (std::size_t i = 0; i < direct.size(); ++i) {
    auto row = direct[i];
    const auto op = fn.code[row.quad].op;
    const bool first = i == 0 || row.quad != direct[i - 1].quad;
    if (first && (boundaries[row.quad] || op == Q::Call ||
                  (row.quad > 0 && jump(fn.code[row.quad - 1].op)))) {
      reusable.clear();
    }
    if ((op == Q::Assign || op == Q::Read) && row.args[0].kind == F::Sym) {
      const auto dest = row.args[0];
      std::erase_if(reusable, [dest](const auto& entry) {
        return std::get<1>(entry.first) == dest || std::get<2>(entry.first) == dest;
      });
    }

    TripleOrigin origin{row.quad, row.temp, {}};
    for (std::size_t j = 0; j < row.args.size(); ++j) {
      auto& arg = row.args[j];
      if (arg.kind != F::Ref) continue;
      origin.refs[j] = arg.value;
      arg.value = static_cast<std::int64_t>(result.order.at(static_cast<std::size_t>(arg.value)));
    }
    auto index = result.table.size();
    if (arithmetic(op) || (relation(op) && first)) {
      index = reusable.try_emplace(Key{row.op, row.args[0], row.args[1]}, index).first->second;
    }
    if (index == result.table.size()) result.table.push_back(row);
    result.order.push_back(index);
    result.origins.push_back(origin);
  }
  return result;
}

void emit_postfix_operand(PostfixGroup& group, Operand operand, const Function& fn,
                          std::map<std::int64_t, std::size_t>& definitions, std::size_t before) {
  if (operand.kind == K::None) return;
  if (operand.kind != K::Temp) {
    group.words.push_back({plain(operand), {}});
    return;
  }
  const auto it = definitions.find(operand.value);
  if (it == definitions.end() || it->second >= before) {
    throw std::invalid_argument("逆波兰式要求组内临时量先定义后单次使用");
  }
  const auto index = it->second;
  definitions.erase(it);
  const auto& q = fn.code[index];
  emit_postfix_operand(group, q.a1, fn, definitions, index);
  emit_postfix_operand(group, q.a2, fn, definitions, index);
  group.words.push_back({{}, name(q.op)});
}

std::vector<PostfixGroup> postfix(const Function& fn) {
  require_pl0_basic(fn);
  std::vector<PostfixGroup> groups;
  std::vector<bool> starts(fn.code.size());
  std::map<std::int64_t, std::size_t> definitions;
  PostfixGroup group{0, {}};
  bool passing_args = false;
  for (std::size_t i = 0; i < fn.code.size(); ++i) {
    const auto& q = fn.code[i];
    if (passing_args && q.op != Q::Param && q.op != Q::Call) {
      throw std::invalid_argument("Param 序列缺少 Call");
    }
    if (arithmetic(q.op)) {
      if (q.res.kind != K::Temp || !definitions.emplace(q.res.value, i).second) {
        throw std::invalid_argument("逆波兰式临时量定义无效");
      }
      continue;
    }
    if (q.op == Q::Assign || q.op == Q::Read || q.op == Q::Label) {
      emit_postfix_operand(group, q.res, fn, definitions, i);
    }
    emit_postfix_operand(group, q.a1, fn, definitions, i);
    emit_postfix_operand(group, q.a2, fn, definitions, i);
    if (q.op == Q::Jmp) group.words.push_back({plain(q.res), {}});
    group.words.push_back({{}, postfix_name(q.op)});
    if (jump(q.op) && q.op != Q::Jmp) group.words.push_back({plain(q.res), {}});
    passing_args = q.op == Q::Param;
    if (passing_args) continue;
    if (!definitions.empty()) throw std::invalid_argument("逆波兰组存在未消费的临时量");
    starts[group.quad] = true;
    groups.push_back(std::move(group));
    group = {i + 1, {}};
  }
  if (group.quad != fn.code.size()) throw std::invalid_argument("逆波兰组缺少结束操作");
  for (const auto& q : fn.code) {
    if (jump(q.op) && !starts[target(q, fn.code.size())]) {
      throw std::invalid_argument("跳转目标须为逆波兰组首");
    }
  }
  return groups;
}

void arg_text(std::ostream& out, FormArg arg) {
  switch (arg.kind) {
    case F::None: out << '-'; break;
    case F::Const: out << arg.value; break;
    case F::Sym: out << 's' << arg.value; break;
    case F::Ref: out << '(' << arg.value << ')'; break;
    case F::Target: out << '@' << arg.value; break;
  }
}

void triple_text(std::ostream& out, std::span<const Triple> code) {
  for (std::size_t i = 0; i < code.size(); ++i) {
    const auto& item = code[i];
    out << '(' << i << ") (" << item.op << ", ";
    arg_text(out, item.args[0]);
    out << ", ";
    arg_text(out, item.args[1]);
    out << ")\n";
  }
}

void arg_json(std::ostream& out, FormArg arg) {
  constexpr std::string_view names[] = {"None", "Const", "Sym", "Ref", "Target"};
  out << "{\"kind\":\"" << names[static_cast<std::size_t>(arg.kind)] << "\",\"value\":" << arg.value
      << '}';
}

template <typename Range, typename Write>
void array(std::ostream& out, const Range& range, Write write) {
  out << '[';
  std::size_t i = 0;
  for (const auto& item : range) {
    if (i != 0) out << ',';
    write(item, i++);
  }
  out << ']';
}

void write_triples(std::ostream& out, const std::vector<Triple>& code) {
  array(out, code, [&](const Triple& row, std::size_t i) {
    out << "{\"index\":" << i << ",\"op\":";
    json::write_string(out, row.op);
    out << ",\"args\":";
    array(out, row.args, [&](FormArg arg, std::size_t) { arg_json(out, arg); });
    out << ",\"quad\":" << row.quad << ",\"temp\":";
    json::write_nullable(out, row.temp);
    out << '}';
  });
}

template <typename Functions, typename Write>
std::string functions_json(const Functions& functions, Write write) {
  auto out = json::stream();
  array(out, functions, [&](const auto& fn, std::size_t) {
    out << "{\"proc\":" << fn.proc << ",\"level\":" << fn.level << ',';
    write(out, fn.code);
    out << '}';
  });
  return out.str();
}

template <typename Functions, typename Convert>
Functions convert_functions(const Module& module, Convert convert) {
  Functions functions;
  for (const auto& fn : module.functions) functions.push_back({fn.proc, fn.level, convert(fn)});
  return functions;
}

}  // namespace

Triples to_triples(const Module& module) { return convert_functions<Triples>(module, triples); }
IndirectTriples to_indirect(const Module& module) {
  return convert_functions<IndirectTriples>(module, indirect);
}
Postfix to_postfix(const Module& module) { return convert_functions<Postfix>(module, postfix); }

std::string triples_text(const Triples& functions) {
  auto out = json::stream();
  for (const auto& fn : functions) {
    out << "proc " << fn.proc << " level " << fn.level << '\n';
    triple_text(out, fn.code);
  }
  return out.str();
}

std::string indirect_triples_text(const IndirectTriples& functions) {
  auto out = json::stream();
  for (const auto& fn : functions) {
    out << "proc " << fn.proc << " level " << fn.level << '\n';
    triple_text(out, fn.code.table);
    out << "order:";
    for (const auto index : fn.code.order) out << ' ' << index;
    out << '\n';
  }
  return out.str();
}

std::string postfix_text(const Postfix& functions) {
  auto out = json::stream();
  for (const auto& fn : functions) {
    out << "proc " << fn.proc << " level " << fn.level << '\n';
    for (const auto& group : fn.code) {
      out << '@' << group.quad << ':';
      for (const auto& word : group.words) {
        out << ' ';
        if (word.op.empty())
          arg_text(out, word.arg);
        else
          out << word.op;
      }
      out << '\n';
    }
  }
  return out.str();
}

std::string triples_json(const Module& module) {
  return functions_json(to_triples(module), [](std::ostream& out, const auto& code) {
    out << "\"code\":";
    write_triples(out, code);
  });
}

std::string indirect_triples_json(const Module& module) {
  return functions_json(to_indirect(module), [](std::ostream& out, const IndirectCode& code) {
    out << "\"table\":";
    write_triples(out, code.table);
    out << ",\"order\":";
    array(out, code.order, [&](std::size_t item, std::size_t) { out << item; });
    out << ",\"origins\":";
    array(out, code.origins, [&](const TripleOrigin& origin, std::size_t) {
      out << "{\"quad\":" << origin.quad << ",\"temp\":";
      json::write_nullable(out, origin.temp);
      out << ",\"refs\":";
      array(out, origin.refs, [&](auto ref, std::size_t) { json::write_nullable(out, ref); });
      out << '}';
    });
  });
}

std::string postfix_json(const Module& module) {
  return functions_json(to_postfix(module), [](std::ostream& out, const auto& code) {
    out << "\"code\":";
    array(out, code, [&](const PostfixGroup& group, std::size_t index) {
      const auto end = std::find_if(group.words.rbegin(), group.words.rend(),
                                    [](const PostfixWord& word) { return !word.op.empty(); });
      out << "{\"index\":" << index << ",\"quad\":" << group.quad << ",\"op\":";
      json::write_string(out, end->op);
      out << ",\"args\":";
      array(out, group.words, [&](const PostfixWord& word, std::size_t) {
        if (word.op.empty()) {
          arg_json(out, word.arg);
        } else {
          out << "{\"kind\":\"Op\",\"value\":";
          json::write_string(out, word.op);
          out << '}';
        }
      });
      out << '}';
    });
  });
}

}  // namespace pl0::ir
