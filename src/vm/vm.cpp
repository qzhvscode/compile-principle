#include "vm.hpp"

#include <algorithm>
#include <charconv>
#include <climits>
#include <limits>
#include <stdexcept>

namespace pl0::backend {
static_assert(std::numeric_limits<int>::digits == 31);

VM::VM(const Program& program, std::istream& input, VMOptions options)
    : code(program), in(input), opt(options), stack{0, 0, -1}, display{0} {
  if (code.code.empty() || opt.maxStack < 3 || opt.maxSteps < 1 || opt.maxInputs < 0)
    throw std::invalid_argument("程序为空或 VM 限额无效");
  int entry = 0;
  for (const auto& proc : code.procs)
    if (proc.level == 0) {
      entry = proc.entry;
      break;
    }
  frames.push_back({0, 0, entry});
  if (opt.history) checkpoint();
}

void VM::fail(const std::string& msg) const {
  int line = p >= 0 && p < static_cast<int>(code.code.size()) ? code.code[p].line : 0;
  throw std::runtime_error("E5000 PC=" + std::to_string(p) + " line=" + std::to_string(line) + " " +
                           msg);
}

int VM::cell(int addr) const {
  if (addr < 0 || addr >= static_cast<int>(stack.size())) fail("栈地址越界");
  return stack[addr];
}
void VM::target(int pc) const {
  if (pc < 0 || pc >= static_cast<int>(code.code.size())) fail("跳转地址越界");
}
int VM::base(int levels) {
  if (levels < 0 || levels > frames.back().level) fail("层差越界");
  if (opt.display) return display.at(frames.back().level - levels);
  int addr = b;
  linkHops += levels;
  while (levels-- > 0) addr = cell(addr);
  return addr;
}
int VM::variable(int levels, int offset) {
  int frame = base(levels);
  auto addr = static_cast<std::int64_t>(frame) + offset;
  if ((offset < 3 && offset != -1) || addr < 0 || addr > t) fail("变量地址越界");
  return static_cast<int>(addr);
}
void VM::need(int count) const {
  if (static_cast<std::int64_t>(t) - count < b + frames.back().size - 1) fail("表达式栈下溢");
}
void VM::top(std::int64_t next) {
  if (next < b - 1 || next < -1) fail("栈下溢");
  if (next >= opt.maxStack) fail("栈溢出");
  t = static_cast<int>(next);
  if (next >= static_cast<int>(stack.size())) stack.resize(static_cast<size_t>(next) + 1);
  peakStack = std::max(peakStack, t + 1);
}
void VM::put(Delta& d, int addr, int value) {
  if (addr < 0 || addr >= opt.maxStack) fail("栈溢出");
  if (addr >= static_cast<int>(stack.size())) stack.resize(static_cast<size_t>(addr) + 1);
  if (opt.history) d.cells.emplace_back(addr, stack[addr]);
  writes.push_back(addr);
  stack[addr] = value;
}

int VM::read() {
  if (consumed >= opt.maxInputs) fail("输入个数超限");
  if (opt.history && consumed < static_cast<int>(inputs.size())) return inputs[consumed++];
  std::string token;
  if (!(in >> token)) fail("输入耗尽");
  int value = 0;
  const char *start = token.data(), *end = start + token.size();
  if (*start == '+') {
    ++start;
    if (start == end || *start == '-') fail("需要 32 位有符号整数");
  }
  auto [stop, error] = std::from_chars(start, end, value);
  if (error != std::errc{} || stop != end) fail("需要 32 位有符号整数");
  if (opt.history) inputs.push_back(value);
  ++consumed;
  return value;
}

// 先用宽整数运算，再取低 32 位。除法保留 C++ 的向零截断规则。
static int binary(int op, int x, int y) {
  switch (op) {
    case 2: return static_cast<int>(static_cast<int64_t>(x) + y);
    case 3: return static_cast<int>(static_cast<int64_t>(x) - y);
    case 4: return static_cast<int>(static_cast<int64_t>(x) * y);
    case 5: return static_cast<int>(static_cast<int64_t>(x) / y);
    case 7: return static_cast<int>(static_cast<int64_t>(x) % y);
    case 8: return x == y;
    case 9: return x != y;
    case 10: return x < y;
    case 11: return x >= y;
    case 12: return x > y;
    default: return x <= y;  // 子码 13 已在调用处检查
  }
}

void VM::step(int* accessed_address) {
  if (accessed_address) *accessed_address = -1;
  if (halted()) return;
  target(p);
  if (steps >= opt.maxSteps) fail("执行步数超限");
  const auto& s = code.code[p];
  int next = p + 1;
  Delta d{p,
          b,
          t,
          i,
          calls,
          peakStack,
          consumed,
          static_cast<int>(frames.size()),
          linkHops,
          output.size(),
          stack.size(),
          display.size(),
          frames.back(),
          -1,
          -1,
          {}};
  writes.clear();
  auto push = [&](int value) {
    top(static_cast<int64_t>(t) + 1);
    put(d, t, value);
  };
  auto setDisplay = [&](int level, int value) {
    d.changedLevel = level;
    if (level >= static_cast<int>(display.size())) display.resize(level + 1, -1);
    d.oldDisplay = display[level];
    display[level] = value;
  };

  try {
    if (s.bounds) {
      need(1);
      if (stack[t] < s.l || stack[t] > s.a) fail("数组下标越界");
    } else if (s.f == Op::LIT)
      push(s.a);
    else if (s.f == Op::INT) {
      auto newTop = static_cast<int64_t>(t) + s.a;
      if (frames.back().size && newTop < b + frames.back().size - 1) fail("INT 退栈越过活动记录");
      if (!frames.back().size && t == b - 1 && s.a >= 3) frames.back().size = s.a;
      top(newTop);
    } else if (s.f == Op::LOD || s.f == Op::LDA || s.f == Op::RED || s.f == Op::STO) {
      int addr = variable(s.l, s.a);
      if (accessed_address) *accessed_address = addr;
      if (s.f == Op::LOD)
        push(cell(addr));
      else if (s.f == Op::LDA)
        push(addr);
      else if (s.f == Op::RED)
        put(d, addr, read());
      else {
        need(1);
        put(d, addr, stack[t]);
        --t;
      }
    } else if (s.f == Op::LDI || s.f == Op::STI) {
      int count = s.f == Op::LDI ? 1 : 2;
      need(count);
      int addr = stack[t - count + 1];
      if (addr < 0 || addr > t - count) fail("间接地址越界");
      if (accessed_address) *accessed_address = addr;
      if (s.f == Op::LDI)
        put(d, t, stack[addr]);
      else {
        put(d, addr, stack[t]);
        t -= 2;
      }
    } else if (s.f == Op::JMP || s.f == Op::JPC) {
      target(s.a);
      if (s.f == Op::JMP)
        next = s.a;
      else {
        need(1);
        if (stack[t--] == 0) next = s.a;
      }
    } else if (s.f == Op::WRT) {
      need(1);
      output.push_back(stack[t--]);
    } else if (s.f == Op::CAL) {
      target(s.a);
      int sl = base(s.l), level = frames.back().level - s.l + 1;
      if (static_cast<int64_t>(t) + 3 >= opt.maxStack) fail("栈溢出");
      int nb = t + 1, saved = -1;
      if (opt.display) {
        setDisplay(level, nb);
        saved = d.oldDisplay;
      }
      put(d, nb, sl);
      put(d, nb + 1, b);
      put(d, nb + 2, next);
      frames.push_back({nb, level, s.a, 0, saved});
      b = nb;
      next = s.a;
      ++calls;
    } else if (s.f == Op::OPR) {
      if (s.a == 0) {
        int ra = cell(b + 2), dl = cell(b + 1);
        if (frames.size() == 1) {
          if (ra != -1) fail("主程序返回地址损坏");
        } else {
          target(ra);
          if (dl != frames[frames.size() - 2].base) fail("动态链损坏");
          if (opt.display) setDisplay(frames.back().level, frames.back().savedDisplay);
          frames.pop_back();
        }
        next = ra;
        t = b - 1;
        b = dl;
      } else if (s.a == 1 || s.a == 6) {
        need(1);
        int x = stack[t];
        put(d, t, s.a == 1 ? static_cast<int>(-static_cast<int64_t>(x)) : x % 2 != 0);
      } else {
        if (s.a < 2 || s.a > 13) fail("未知 OPR 子码");
        need(2);
        int x = stack[t - 1], y = stack[t];
        if ((s.a == 5 || s.a == 7) && y == 0) fail("除数为零");
        --t;
        put(d, t, binary(s.a, x, y));
      }
    } else
      fail("未知指令 " + std::string(s.name()));
  } catch (...) {
    restore(d);
    writes.clear();
    throw;
  }
  i = p;
  p = next;
  ++steps;
  if (opt.history) {
    auto change = edits.find(steps);
    if (change != edits.end())
      for (auto [addr, value] : change->second) put(d, addr, value);
    if (steps > static_cast<int>(log.size())) log.push_back(std::move(d));
    if (steps % 256 == 0) checkpoint();
  }
}

void VM::restore(const Delta& d) {
  for (auto it = d.cells.rbegin(); it != d.cells.rend(); ++it) stack[it->first] = it->second;
  stack.resize(d.stackSize);
  frames.resize(d.frameCount);
  frames.back() = d.oldFrame;
  if (d.changedLevel >= 0) display[d.changedLevel] = d.oldDisplay;
  display.resize(d.displaySize);
  output.resize(d.outputSize);
  consumed = d.consumed;
  p = d.p;
  b = d.b;
  t = d.t;
  i = d.i;
  calls = d.calls;
  peakStack = d.peak;
  linkHops = d.hops;
}

bool VM::back() {
  if (!opt.history || !steps) return false;
  restore(log[--steps]);
  writes.clear();
  // 调试器看到的始终是当前时间点上一条指令的写集合，连续向后查观察点也适用。
  if (steps)
    for (auto cell : log[steps - 1].cells) writes.push_back(cell.first);
  return true;
}
void VM::checkpoint() {
  checkpoints.insert_or_assign(steps, Snapshot{p, b, t, i, steps, calls, peakStack, consumed,
                                               linkHops, stack, display, output, frames});
  // 完整快照比较大。始终保留第 0 步和最近八个检查点。
  if (checkpoints.size() > 9) checkpoints.erase(std::next(checkpoints.begin()));
}
void VM::seek(int n) {
  if (!opt.history || n < 0 || n > static_cast<int>(log.size())) fail("历史步号越界");
  const auto& s = std::prev(checkpoints.upper_bound(n))->second;
  p = s.p;
  b = s.b;
  t = s.t;
  i = s.i;
  steps = s.steps;
  calls = s.calls;
  peakStack = s.peak;
  consumed = s.consumed;
  linkHops = s.hops;
  stack = s.stack;
  display = s.display;
  output = s.output;
  frames = s.frames;
  writes.clear();
  if (steps)
    for (auto cell : log[steps - 1].cells) writes.push_back(cell.first);
  while (steps < n) step();
}
void VM::edit(int addr, int value) {
  if (!opt.history || addr < 0 || addr > t) fail("可修改范围为调试中活动的变量");
  for (const auto& f : frames)
    if (addr >= f.base && addr < f.base + 3) fail("不能修改活动记录连接单元");
  // 修改当前分支后，后续历史必须重算；第 n 步之前仍可以回退。
  log.resize(steps);
  checkpoints.erase(checkpoints.upper_bound(steps), checkpoints.end());
  edits.erase(edits.upper_bound(steps), edits.end());
  if (steps) log.back().cells.emplace_back(addr, stack[addr]);
  edits[steps][addr] = value;
  writes.push_back(addr);
  stack[addr] = value;
  if (checkpoints.count(steps)) checkpoint();
}
}  // namespace pl0::backend
