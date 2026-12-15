#include "backend.hpp"

#include <algorithm>
#include <charconv>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>

namespace pl0::backend {
using std::string;
using std::vector;
namespace {
[[noreturn]] void fail(const string& s) {
  throw std::runtime_error(s);
}
std::optional<int> number(const string& s) {
  int n = 0;
  auto [p, e] = std::from_chars(s.data(), s.data() + s.size(), n);
  if (e != std::errc{} || p != s.data() + s.size()) return {};
  return n;
}
int integer(const string& s) {
  auto n = number(s);
  if (!n) fail("invalid 32-bit integer: " + s);
  return *n;
}
vector<string> words(string line) {
  line.resize(line.find(';') == string::npos ? line.size() : line.find(';'));
  std::istringstream in(line);
  vector<string> w;
  for (string s; in >> s;) w.push_back(s);
  return w;
}
struct Quad {
  int id, line;
  string op, a, b, dst;
};
struct Unit {
  string name, parent;
  int level = 0, params = 0, size = 3;
  bool returnsValue = false;
  vector<Slot> slots;
  std::map<string, int> vars, widths;
  vector<Quad> qs;
};
const std::map<string, int> ops = {{"+", 2},   {"-", 3},  {"*", 4},  {"/", 5},
                                   {"mod", 7}, {"=", 8},  {"<>", 9}, {"<", 10},
                                   {">=", 11}, {">", 12}, {"<=", 13}};
bool binary(const string& s) {
  return ops.count(s) != 0;
}
bool conditional(const string& s) {
  return s == "jodd" ||
         (s.size() > 1 && s[0] == 'j' && ops.count(s.substr(1)) && ops.at(s.substr(1)) >= 8);
}
bool temporary(const string& s) {
  return s.size() > 1 && s[0] == '%';
}
bool expr(const string& s) {
  return binary(s) || s == "neg" || s == "odd";
}
bool ident(const string& s) {
  auto letter = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; };
  return !s.empty() && letter(s[0]) && std::all_of(s.begin(), s.end(), [&](char c) {
    return letter(c) || (c >= '0' && c <= '9') || c == '.';
  });
}
void slot(Unit& u, const string& s, int count) {
  if ((!ident(s) && !temporary(s)) || u.vars.count(s) || count < 1 || count > 1000000 - u.size)
    fail("invalid or duplicate slot " + s);
  u.vars[s] = u.size;
  u.widths[s] = count;
  u.slots.push_back({u.size, s});
  u.size += count;
}
vector<Unit> read_ir(std::istream& in) {
  vector<Unit> us;
  Unit* u = nullptr;
  std::set<string> names;
  int row = 0;
  try {
    for (string line; std::getline(in, line);) {
      ++row;
      auto w = words(line);
      if (w.empty()) continue;
      if (w[0] == "proc" && w.size() == 3 && !u) {
        if (!ident(w[1]) || !names.insert(w[1]).second)
          fail("invalid or duplicate procedure " + w[1]);
        us.emplace_back();
        u = &us.back();
        u->name = w[1];
        u->parent = w[2];
      } else if (!u)
        fail("expected proc NAME PARENT");
      else if (w[0] == "end" && w.size() == 1)
        u = nullptr;
      else if ((w[0] == "param" || w[0] == "local") &&
               (w.size() == 2 || (w[0] == "local" && w.size() == 3)) && u->qs.empty()) {
        if (w[0] == "param" && u->size != 3 + u->params) fail("parameters must come first");
        if (!ident(w[1])) fail("invalid variable name");
        slot(*u, w[1], w.size() == 3 ? integer(w[2]) : 1);
        if (w[0] == "param") ++u->params;
      } else if (w.size() == 6) {
        Quad q{integer(w[0]), integer(w[1]), w[2], w[3], w[4], w[5]};
        if (q.id < 0 || q.line < 1) fail("invalid quad id or source line");
        if (q.op == "retval") {
          if (u->parent == "-") fail("main cannot return a value");
          u->returnsValue = true;
        }
        u->qs.push_back(q);
      } else
        fail("expected declaration or ID LINE OP ARG1 ARG2 RESULT");
    }
    if (u || us.empty()) fail("missing end or empty program");
  } catch (const std::exception& e) {
    fail("IR line " + std::to_string(row) + ": " + e.what());
  }
  return us;
}
struct Fix {
  int pc;
  string proc;
  int q;
};  // q=-1 表示过程入口
using Locate = std::pair<int, int>;
}  // namespace

// 先记录四元式与指令的对应关系，代码布局确定后统一填跳转地址。
Program compile_ir(std::istream& input, bool optimize, std::istream* rules) {
  auto us = read_ir(input);
  std::map<string, int> index;
  int root = -1;
  for (int i = 0; i < int(us.size()); ++i) {
    index[us[i].name] = i;
    if (us[i].parent == "-") {
      if (root != -1) fail("multiple main procedures");
      root = i;
    }
  }
  if (root < 0 || us[root].params) fail("one parameterless main procedure required");
  for (auto& u : us) {
    std::set<string> seen;
    for (auto p = u.parent; p != "-"; p = us[index.at(p)].parent) {
      if (!index.count(p) || !seen.insert(p).second) fail("missing or cyclic parent: " + p);
      ++u.level;
    }
  }
  // 可导入 C 组证明过的中性元规则。限制为不改变任何 32 位输入的四种局部变换。
  std::set<std::pair<int, int>> identities = {{0, 2}};
  if (rules)
    for (string s; std::getline(*rules, s);) {
      auto w = words(s);
      if (w.empty()) continue;
      if (w.size() != 2) fail("expected neutral literal and OPR subcode");
      auto r = std::make_pair(integer(w[0]), integer(w[1]));
      const std::set<std::pair<int, int>> safe = {{0, 2}, {0, 3}, {1, 4}, {1, 5}};
      if (!safe.count(r)) fail("unsupported peephole rule");
      identities.insert(r);
    }
  Program out;
  vector<Fix> fixes = {{0, us[root].name, -1}};
  out.code.push_back({"JMP", 0, 0, 0, -1});
  std::map<std::pair<string, int>, int> labels;
  vector<int> order;
  for (int i = 0; i < int(us.size()); ++i)
    if (i != root) order.push_back(i);
  order.push_back(root);
  for (int ui : order) {
    auto& u = us[ui];
    auto& qs = u.qs;
    if (qs.empty() || qs.back().op != "ret") fail(u.name + ": missing final ret");
    std::set<int> leaders;
    std::set<string> addressTaken;
    std::map<int, int> ordinal;
    std::map<string, int> uses, defs, last;
    for (int i = 0; i < int(qs.size()); ++i) {
      auto& q = qs[i];
      if (!ordinal.emplace(q.id, i).second) fail("duplicate quad id in " + u.name);
      if (q.op == "j" || conditional(q.op)) leaders.insert(integer(q.dst));
      if (q.op == "addr") addressTaken.insert(q.a);
      for (const auto& v : {q.a, q.b})
        if (temporary(v)) {
          ++uses[v];
          last[v] = i;
        }
      if (temporary(q.dst)) {
        if (q.op == "storeidx")
          ++uses[q.dst];
        else
          ++defs[q.dst];
        last[q.dst] = i;
      }
    }
    for (auto& [v, count] : uses)
      if (!defs.count(v)) fail("undefined temporary " + v);
    for (int target : leaders)
      if (!ordinal.count(target)) fail("unknown jump in " + u.name);
    // 只将紧邻消费者、仅用一次的表达式内联；跨跳转入口的值始终落槽。
    std::set<string> folded;
    int chainLength = 0;
    for (int i = 0; i + 1 < int(qs.size()); ++i) {
      auto& q = qs[i];
      auto& n = qs[i + 1];
      if (chainLength < 64 && expr(q.op) && temporary(q.dst) && uses[q.dst] == 1 &&
          defs[q.dst] == 1 && !leaders.count(n.id) && n.a == q.dst &&
          (expr(n.op) || n.op == ":=" || n.op == "param" || n.op == "write" || conditional(n.op))) {
        folded.insert(q.dst);
        ++chainLength;
      } else
        chainLength = 0;
    }
    // 无控制流跨越的单赋值临时量可以按生命期复用槽位。
    vector<std::pair<int, int>> freeAfter;
    int declaredSize = u.size;
    for (int i = 0; i < int(qs.size()); ++i) {
      auto v = qs[i].dst;
      if (qs[i].op == "storeidx" || !temporary(v) || folded.count(v) || u.vars.count(v)) continue;
      bool local = defs[v] == 1 && last[v] >= i && !addressTaken.count(v);
      if (local)
        for (int k = i; k <= last[v]; ++k)
          if (leaders.count(qs[k].id) || qs[k].op == "j" || conditional(qs[k].op)) {
            local = false;
            break;
          }
      auto it = std::find_if(freeAfter.begin(), freeAfter.end(),
                             [&](auto p) { return local && p.first < i; });
      if (it != freeAfter.end()) {
        u.vars[v] = it->second;
        it->first = last[v];
      } else {
        slot(u, v, 1);
        if (local) freeAfter.emplace_back(last[v], u.vars[v]);
      }
    }
    auto find = [&](const string& v) -> Locate {
      for (int p = ui; p >= 0;) {
        if (auto it = us[p].vars.find(v); it != us[p].vars.end())
          return {u.level - us[p].level, it->second};
        p = us[p].parent == "-" ? -1 : index.at(us[p].parent);
      }
      fail(u.name + ": unknown operand " + v);
    };
    int src = qs.front().line, id = -1;
    auto emit = [&](string op, int l, int a) { out.code.push_back({op, l, a, src, id}); };
    auto mem = [&](string op, const string& v) {
      auto [l, a] = find(v);
      emit(op, l, a);
    };
    labels[{u.name, -1}] = static_cast<int>(out.code.size());
    out.procs.push_back({int(out.code.size()), u.level, u.size, u.name, u.slots});
    emit("INT", 0, u.size);
    // 主帧初始清零；重用的过程帧必须显式清局部变量，保留实参。
    if (ui != root)
      for (int a = 3 + u.params; a < declaredSize; ++a) {
        emit("LIT", 0, 0);
        emit("STO", 0, a);
      }
    auto jump = [&](string op, int target) {
      fixes.push_back({int(out.code.size()), u.name, target});
      emit(op, 0, 0);
    };
    std::map<string, Quad> pending;
    std::function<void(const string&)> load;
    std::function<void(const Quad&)> compute = [&](const Quad& q) {
      src = q.line;
      id = q.id;
      load(q.a);
      if (optimize && binary(q.op) && number(q.b) && identities.count({integer(q.b), ops.at(q.op)}))
        return;
      if (binary(q.op)) load(q.b);
      src = q.line;
      id = q.id;
      emit("OPR", 0, q.op == "neg" ? 1 : q.op == "odd" ? 6 : ops.at(q.op));
    };
    load = [&](const string& v) {
      if (auto it = pending.find(v); it != pending.end()) {
        int l = src, n = id;
        compute(it->second);
        src = l;
        id = n;
      } else if (auto n = number(v))
        emit("LIT", 0, *n);
      else
        mem("LOD", v);
    };
    for (int i = 0; i < int(qs.size()); ++i) {
      auto& q = qs[i];
      src = q.line;
      id = q.id;
      labels[{u.name, q.id}] = int(out.code.size());
      if (expr(q.op)) {
        if (folded.count(q.dst))
          pending[q.dst] = q;
        else {
          compute(q);
          mem("STO", q.dst);
        }
      } else if (q.op == ":=") {
        load(q.a);
        mem("STO", q.dst);
      } else if (q.op == "read")
        mem("RED", q.dst);
      else if (q.op == "write") {
        load(q.a);
        emit("WRT", 0, 0);
      } else if (q.op == "ret")
        emit("OPR", 0, 0);
      else if (q.op == "retval") {
        load(q.a);
        emit("STO", 0, -1);
      } else if (q.op == "j")
        jump("JMP", integer(q.dst));
      else if (conditional(q.op)) {
        load(q.a);
        if (q.op != "jodd") load(q.b);
        emit("OPR", 0, q.op == "jodd" ? 6 : ops.at(q.op.substr(1)));
        // 真出口就是下一基本块时，一条 JPC 可以同时表达真假两个出口。
        if (i + 2 < int(qs.size()) && qs[i + 1].op == "j" && !leaders.count(qs[i + 1].id) &&
            integer(q.dst) == qs[i + 2].id) {
          const auto& f = qs[++i];
          labels[{u.name, f.id}] = int(out.code.size());
          jump("JPC", integer(f.dst));
        } else {
          emit("JPC", 0, int(out.code.size()) + 2);
          jump("JMP", integer(q.dst));
        }
      } else if (q.op == "param" || q.op == "call") {
        int j = i;
        while (j < int(qs.size()) && qs[j].op == "param") ++j;
        if (j == int(qs.size()) || qs[j].op != "call") fail("param group must end with call");
        const auto& call = qs[j];
        if (!index.count(call.a) || index.at(call.a) == root) fail("invalid callee " + call.a);
        auto& callee = us[index.at(call.a)];
        if (integer(call.b) != j - i || callee.params != j - i) fail("argument count: " + call.a);
        int p = ui;
        while (p != root && us[p].name != callee.parent) p = index.at(us[p].parent);
        if (us[p].name != callee.parent) fail("callee outside lexical scope: " + call.a);
        // §9 调用约定：只要被调者会写 B-1，就必须留返回槽，哪怕调用者丢弃结果。
        if (!callee.returnsValue && call.dst != "-") fail("no return value: " + call.a);
        emit("INT", 0, callee.returnsValue ? 4 : 3);
        for (int k = i; k < j; ++k) {
          if (k > i && leaders.count(qs[k].id)) fail("jump into parameter list");
          src = qs[k].line;
          id = qs[k].id;
          load(qs[k].a);
        }
        if (i != j && leaders.count(call.id)) fail("jump skips arguments");
        src = call.line;
        id = call.id;
        emit("INT", 0, -(3 + j - i));
        fixes.push_back({int(out.code.size()), callee.name, -1});
        emit("CAL", u.level - us[p].level, 0);
        if (call.dst != "-")
          mem("STO", call.dst);
        else if (callee.returnsValue)
          emit("INT", 0, -1);
        i = j;
      } else if (q.op == "addr") {
        mem("LDA", q.a);
        mem("STO", q.dst);
      } else if (q.op == "loadind") {
        load(q.a);
        emit("LDI", 0, 0);
        mem("STO", q.dst);
      } else if (q.op == "storeind") {
        load(q.a);
        load(q.b);
        emit("STI", 0, 0);
      } else if (q.op == "bound") {
        load(q.a);
        emit("BND", integer(q.b), integer(q.dst));
        emit("INT", 0, -1);
      } else if (q.op == "loadidx" || q.op == "storeidx") {
        auto [l, off] = find(q.a);
        int owner = ui;
        for (int k = 0; k < l; ++k) owner = index.at(us[owner].parent);
        emit("LDA", l, off);
        load(q.b);
        emit("BND", 0, us[owner].widths.at(q.a) - 1);
        emit("OPR", 0, 2);
        if (q.op == "loadidx") {
          emit("LDI", 0, 0);
          mem("STO", q.dst);
        } else {
          load(q.dst);
          emit("STI", 0, 0);
        }
      } else
        fail("unknown operation " + q.op);
    }
  }
  for (auto& f : fixes) {
    auto it = labels.find({f.proc, f.q});
    if (it == labels.end()) fail("jump has no target");
    out.code[f.pc].a = it->second;
  }
  if (optimize) {
    // 穿过只含 JMP 的块；遇到循环保留其循环语义。
    for (auto& ins : out.code)
      if (ins.name() == "JMP" || ins.name() == "JPC") {
        std::set<int> seen;
        int a = ins.a;
        while (a >= 0 && a < int(out.code.size()) && out.code[a].name() == "JMP" &&
               seen.insert(a).second)
          a = out.code[a].a;
        ins.a = a;
      }
    std::set<int> live;
    vector<int> todo = {0};
    for (const auto& f : out.procs) todo.push_back(f.entry);
    while (!todo.empty()) {
      int pc = todo.back();
      todo.pop_back();
      if (pc < 0 || pc >= int(out.code.size()) || !live.insert(pc).second) continue;
      const auto& ins = out.code[pc];
      if (ins.name() == "JMP" || ins.name() == "JPC" || ins.name() == "CAL") todo.push_back(ins.a);
      if (ins.name() != "JMP" && !(ins.name() == "OPR" && ins.a == 0)) todo.push_back(pc + 1);
    }
    vector<int> remap(out.code.size(), -1);
    vector<Instruction> kept;
    for (int pc : live) {
      remap[pc] = int(kept.size());
      kept.push_back(out.code[pc]);
    }
    for (auto& ins : kept)
      if (ins.name() == "JMP" || ins.name() == "JPC" || ins.name() == "CAL")
        ins.a = remap.at(ins.a);
    for (auto& p : out.procs) p.entry = remap.at(p.entry);
    out.code = std::move(kept);
  }
  check_program(out);
  return out;
}

void check_program(const Program& p) {
  if (p.code.empty()) fail("empty P-code");
  std::set<int> entries;
  int mains = 0;
  for (const auto& f : p.procs) {
    if (f.entry < 0 || f.entry >= int(p.code.size()) || f.level < 0 || f.size < 3 ||
        !entries.insert(f.entry).second)
      fail("invalid frame metadata");
    if (p.code[f.entry].name() != "INT" || p.code[f.entry].a != f.size)
      fail("frame size disagrees with INT");
    if (!f.level) ++mains;
    for (const auto& slot : f.slots)
      if (slot.offset < 3 || slot.offset >= f.size) fail("invalid variable offset");
  }
  if (!p.procs.empty() && mains != 1) fail("invalid main frame");
  for (const auto& ins : p.code) {
    if (ins.name() != "BND" && ins.l < 0) fail("invalid lexical distance");
    if (ins.name() == "BND" && ins.a < ins.l) fail("invalid index range");
    if ((ins.name() == "JMP" || ins.name() == "JPC" || ins.name() == "CAL") &&
        (ins.a < 0 || ins.a >= int(p.code.size())))
      fail("jump outside CODE");
    if (ins.name() == "CAL" && !entries.empty() && !entries.count(ins.a))
      fail("call target is not a procedure entry");
    if (ins.name() == "OPR" && (ins.a < 0 || ins.a > 13)) fail("unknown OPR subcode");
  }
}

void write_code(const Program& p, std::ostream& out) {
  for (auto& f : p.procs) {
    out << ".proc " << f.entry << ' ' << f.level << ' ' << f.size << ' ' << f.name << '\n';
    for (const auto& s : f.slots)
      out << ".slot " << f.entry << ' ' << s.offset << ' ' << s.name << '\n';
  }
  for (const auto& i : p.code) {
    out << i.name() << ' ' << i.l << ' ' << i.a << ' ' << i.line << ' ' << i.quad;
    if (i.prov != kNoProv) out << ' ' << i.prov;
    out << '\n';
  }
}
Program read_code(std::istream& in) {
  Program p;
  int row = 0;
  try {
    for (string s; std::getline(in, s);) {
      ++row;
      std::replace(s.begin(), s.end(), ',', ' ');
      auto w = words(s);
      if (w.empty()) continue;
      if (w[0] == ".proc" && w.size() == 5)
        p.procs.push_back({integer(w[1]), integer(w[2]), integer(w[3]), w[4], {}});
      else if (w[0] == ".slot" && w.size() == 4) {
        int entry = integer(w[1]);
        auto it =
            std::find_if(p.procs.begin(), p.procs.end(), [&](auto& f) { return f.entry == entry; });
        if (it == p.procs.end()) fail("unknown .slot procedure");
        it->slots.push_back({integer(w[2]), w[3]});
      } else if (w.size() == 5 && number(w[0]).has_value()) {
        // B 的原型输出「PC OP L,A 行:列」。核对 PC 后，沿用源行做运行时定位。
        if (integer(w[0]) != static_cast<int>(p.code.size())) fail("nonsequential P-code address");
        auto colon = w[4].find(':');
        if (colon == string::npos) fail("expected source line:column");
        const int line = integer(w[4].substr(0, colon));
        if (line < 0 || integer(w[4].substr(colon + 1)) < 0) fail("invalid source position");
        p.code.emplace_back(w[1], integer(w[2]), integer(w[3]), line);
      } else if (w.size() == 3 || w.size() == 5 || w.size() == 6) {
        auto& ins = p.code.emplace_back(w[0], integer(w[1]), integer(w[2]),
                                        w.size() > 3 ? integer(w[3]) : row,
                                        w.size() > 3 ? integer(w[4]) : -1);
        if (w.size() == 6) {
          const auto& v = w[5];
          const auto result = std::from_chars(v.data(), v.data() + v.size(), ins.prov);
          if (result.ec != std::errc{} || result.ptr != v.data() + v.size())
            fail("invalid provenance id");
        }
      } else
        fail("expected OP L A [LINE QUAD [PROV]] or PC OP L,A LINE:COLUMN");
    }
    check_program(p);
  } catch (const std::exception& e) {
    fail("P-code line " + std::to_string(row) + ": " + e.what());
  }
  return p;
}
}  // namespace pl0::backend
