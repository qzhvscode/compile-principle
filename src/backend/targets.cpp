#include "targets.hpp"

#include <algorithm>
#include <cstdint>

#include "target_blocks.hpp"
namespace pl0::backend::target {
Module layout(const Program& p, bool lifted) {
  Module m;
  auto procs = p.procs;
  std::sort(procs.begin(), procs.end(),
            [](const Proc& a, const Proc& b) { return a.entry < b.entry; });
  for (size_t i = 0; i < procs.size(); ++i) {
    const auto& f = procs[i];
    int end = i + 1 < procs.size() ? procs[i + 1].entry : int(p.code.size());
    require(f.entry >= 0 && f.entry < end && end <= int(p.code.size()), "过程地址不合法");
    m.entries[f.entry] = int(i);
    m.funcs.push_back({f, end, {}, {}});
    if (f.level == 0) {
      require(m.main < 0, "主程序重复");
      m.main = int(i);
    }
  }
  require(m.main >= 0, "缺少主程序元数据");
  int entry = m.funcs[m.main].proc.entry;
  m.initialJump = entry != 0;
  require(!m.initialJump || (p.code[0].name() == "JMP" && p.code[0].a == entry),
          "第 0 条指令应跳到主程序");
  // 内层过程直接引用的变量。互调、递归还需要传递被调者用到的外层地址。
  for (auto& f : m.funcs)
    for (int pc = f.proc.entry; pc < f.end; ++pc) {
      const auto& i = p.code[pc];
      if (usesFrame(i.name())) {
        require(i.l >= 0 && i.l <= f.proc.level, "变量层差错误");
        if (lifted && i.l) f.captures.emplace(f.proc.level - i.l, i.a);
      }
      if (i.name() == "CAL") {
        require(m.entries.count(i.a), "CAL 目标缺少过程声明");
        require(m.funcs[m.entries.at(i.a)].proc.level == f.proc.level - i.l + 1, "CAL 层差错误");
      }
    }
  bool changed = lifted;
  while (changed) {
    changed = false;
    for (auto& f : m.funcs)
      for (int pc = f.proc.entry; pc < f.end; ++pc)
        if (p.code[pc].name() == "CAL") {
          const auto& child = m.funcs[m.entries.at(p.code[pc].a)];
          for (auto c : child.captures)
            if (c.first < f.proc.level) changed |= f.captures.insert(c).second;
        }
  }
  return m;
}
struct Select {
  Block& block;
  const Function& fn;
  int line;
  bool lifted;
  void op(const std::string& name, int arg = 0) { block.ops.push_back({name, arg}); }
  void k(int n) { op("i32.const", n); }
  void get(int n) { op("local.get", n); }
  void set(int n) { op("local.set", n); }
  void g(int n) { op("global.get", n); }
  void put(int n) { op("global.set", n); }
  void call(int n) { op("call", n); }
  int x() const { return fn.params() + 1; }
  int y() const { return x() + 1; }
  void add(int n) {
    if (n) {
      k(n);
      op("i32.add");
    }
  }
  void count(int index, int n) {
    if (n) {
      g(index);
      add(n);
      put(index);
    }
  }
  void check(int code) {
    k(code);
    k(line);
    call(CHECK);
  }  // 栈顶为真时报错
  void load() {
    k(line);
    call(LOAD);
  }
  void store() {
    k(line);
    call(STORE);
  }
  void push() {
    set(y());
    g(SP);
    add(1);
    put(SP);
    g(SP);
    get(y());
    store();
  }
  void need() {
    g(SP);
    get(0);
    add(fn.proc.size);
    op("i32.lt_s");
    check(2);
  }
  void pop() {
    need();
    g(SP);
    load();
    g(SP);
    add(-1);
    put(SP);
  }
  void base(int l) {
    get(0);
    for (int i = 0; i < l; ++i) load();
    count(HOPS, l);
  }
  void address(int level, int offset) {
    if (lifted && level < fn.proc.level) {
      auto it = fn.captures.find({level, offset});
      require(it != fn.captures.end(), "缺少捕获变量");
      get(1 + int(std::distance(fn.captures.begin(), it)));
    } else {
      base(fn.proc.level - level);
      add(offset);
    }
  }
  void variable(int level, int offset) {
    address(level, offset);
    set(x());
    if (offset < 3 && offset != -1) {
      k(1);
      check(2);
    }
    get(x());
    g(SP);
    op("i32.gt_u");
    check(2);
    get(x());
  }
  void instruction(const Instruction& i, int pc, const Module& mod) {
    line = i.line;
    k(line);
    put(LINE);
    k(pc);
    put(PC);
    count(STEPS, 1);
    g(STEPS);
    k(1000000);
    op("i32.gt_u");
    check(4);
    const int l = i.l, a = i.a, decl = fn.proc.level - l;
    const auto& name = i.name();
    if (name == "JMP") {
      block.yes = a;
      return;
    }
    if (name == "JPC") {
      pop();
      block.yes = pc + 1;
      block.no = a;
      return;
    }
    if (name == "INT") {
      if (a > 65536 || a < -65536) {
        k(1);
        check(2);
        return;
      }
      g(SP);
      add(a);
      put(SP);
      g(SP);
      add(1);
      k(65536);
      op("i32.gt_u");
      check(2);
      g(SP);
      get(0);
      add(fn.proc.size - 1);
      op("i32.lt_s");
      check(2);
      return;
    }
    if (name == "LIT") {
      k(a);
      push();
      return;
    }
    if (name == "LOD" || name == "LDA") {
      variable(decl, a);
      if (name == "LOD") load();
      push();
      return;
    }
    if (name == "LDI") {
      pop();
      set(x());
      get(x());
      g(SP);
      op("i32.gt_u");
      check(2);
      get(x());
      load();
      push();
      return;
    }
    if (name == "STI") {
      pop();
      set(y());
      pop();
      set(x());
      get(x());
      g(SP);
      op("i32.gt_u");
      check(2);
      get(x());
      get(y());
      store();
      return;
    }
    if (name == "RED" || name == "STO") {
      variable(decl, a);
      if (name == "RED") {
        k(line);
        call(READ);
      } else
        pop();
      store();
      return;
    }
    if (name == "WRT") {
      pop();
      call(WRITE);
      return;
    }
    if (name == "BND") {
      need();
      g(SP);
      load();
      set(x());
      get(x());
      k(l);
      op("i32.lt_s");
      get(x());
      k(a);
      op("i32.gt_s");
      op("i32.or");
      check(3);
      return;
    }
    if (name == "CAL") {
      int target = mod.entries.at(a);
      const auto& child = mod.funcs[target];
      count(CALLS, 1);
      count(ARGS, int(child.captures.size()));
      g(SP);
      add(1);
      set(x());
      get(x());
      if (lifted)
        k(0);
      else
        base(l);
      store();
      get(x());
      add(1);
      get(0);
      store();
      get(x());
      add(2);
      k(pc + 1);
      store();
      get(x());
      for (auto c : child.captures) address(c.first, c.second);
      call(FIRST_FN + target);
      return;
    }
    require(name == "OPR" && a >= 0 && a <= 13,
            "未知指令 " + std::string(name) + " " + std::to_string(a));
    if (a == 0) {
      get(0);
      add(-1);
      put(SP);
      return;
    }
    if (a == 1) {
      k(0);
      pop();
      op("i32.sub");
      push();
      return;
    }
    if (a == 6) {
      pop();
      k(1);
      op("i32.and");
      push();
      return;
    }
    static const char* operations[] = {"",          "",         "i32.add",   "i32.sub", "i32.mul",
                                       "i32.div_s", "",         "i32.rem_s", "i32.eq",  "i32.ne",
                                       "i32.lt_s",  "i32.ge_s", "i32.gt_s",  "i32.le_s"};
    pop();
    set(y());
    pop();
    set(x());
    if (a == 5 || a == 7) {
      get(y());
      op("i32.eqz");
      check(1);
      // INT_MIN / -1 的结果按 32 位回绕。将该次除数换成 1，也保留取余结果 0。
      k(1);
      get(y());
      get(y());
      k(-1);
      op("i32.eq");
      get(x());
      k(INT32_MIN);
      op("i32.eq");
      op("i32.and");
      op("select");
      set(y());
    }
    get(x());
    get(y());
    op(operations[a]);
    push();
  }
};
Module selectInstructions(const Program& p, bool lifted) {
  auto m = layout(p, lifted);
  for (auto& f : m.funcs) {
    std::set<int> leaders = {f.proc.entry};
    for (int pc = f.proc.entry; pc < f.end; ++pc) {
      const auto& i = p.code[pc];
      if (i.name() == "JMP" || i.name() == "JPC") {
        require(i.a >= f.proc.entry && i.a < f.end, "跳转跨越过程边界");
        leaders.insert(i.a);
      }
      if ((i.name() == "JMP" || i.name() == "JPC" || (i.name() == "OPR" && i.a == 0)) &&
          pc + 1 < f.end)
        leaders.insert(pc + 1);
    }
    for (auto it = leaders.begin(); it != leaders.end(); ++it) {
      int start = *it, end = std::next(it) == leaders.end() ? f.end : *std::next(it);
      Block b{start, -1, -1, {}};
      Select s{b, f, 0, lifted};
      for (int pc = start; pc < end; ++pc) s.instruction(p.code[pc], pc, m);
      auto last = p.code[end - 1];
      if (b.yes == -1 && !(last.name() == "OPR" && last.a == 0)) {
        require(end < f.end, "过程末尾缺少返回");
        b.yes = end;
      }
      require(b.yes < f.end && b.no < f.end, "条件跳转越界");
      f.blocks.push_back(std::move(b));
    }
  }
  return m;
}
}  // namespace pl0::backend::target
namespace pl0::backend {
void emit_target(const Program& p, const std::string& target, std::ostream& out, bool lifted) {
  auto module = target::selectInstructions(p, lifted);
  if (target == "llvm")
    target::emit_llvm(module, out);
  else if (target == "wat" || target == "wasm")
    target::emit_wasm(module, out, target == "wasm");
  else
    throw std::runtime_error("未知真实目标：" + target);
  if (!out) throw std::runtime_error("写入目标文件失败");
}
}  // namespace pl0::backend
