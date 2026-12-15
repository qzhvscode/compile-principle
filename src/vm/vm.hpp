#pragma once
#include <cstdint>
#include <istream>
#include <map>
#include <utility>

#include "../backend/program.hpp"

namespace pl0::backend {
struct VMOptions {
  bool display = false, history = false;
  int maxSteps = 1000000, maxStack = 65536, maxInputs = 100000;
};

struct Frame {
  int base, level, entry;  // 本帧基址、静态层、过程入口地址
  int size = 0, savedDisplay = -1;
};

class VM {
 public:
  VM(const Program& program, std::istream& input, VMOptions options = {});
  bool halted() const { return p == -1; }
  int inputs_read() const { return consumed; }  // 已成功读入的整数个数，回退时同步恢复
  // 调试方可取回本步实际访问的变量地址，其余指令写入 -1。
  void step(int* accessed_address = nullptr);
  bool back();
  void seek(int n);  // 跳到已记录的第 n 步
  int cell(int absolute) const;
  void edit(int absolute, int value);

  int p = 0, b = 0, t = -1, i = -1;  // 下一指令、基址、栈顶、上次执行的指令地址
  int steps = 0, calls = 0, peakStack = 0;
  std::int64_t linkHops = 0;
  std::vector<int> output, writes;
  std::vector<Frame> frames;

 private:
  const Program& code;
  std::istream& in;
  VMOptions opt;
  std::vector<int> stack, display, inputs;
  int consumed = 0;
  // 每步只记录被改写的单元；CAL / 返回只改变一个活动记录。
  struct Delta {
    int p, b, t, i, calls, peak, consumed, frameCount;
    std::int64_t hops;
    size_t outputSize, stackSize, displaySize;
    Frame oldFrame;
    int changedLevel = -1, oldDisplay = -1;
    std::vector<std::pair<int, int>> cells;
  };
  struct Snapshot {
    int p, b, t, i, steps, calls, peak, consumed;
    std::int64_t hops;
    std::vector<int> stack, display, output;
    std::vector<Frame> frames;
  };
  std::vector<Delta> log;
  std::map<int, Snapshot> checkpoints;
  std::map<int, std::map<int, int>> edits;

  [[noreturn]] void fail(const std::string& msg) const;
  void target(int pc) const;
  int base(int levels);
  int variable(int levels, int offset);
  void need(int count) const;
  void top(std::int64_t next);
  void put(Delta& d, int address, int value);
  void restore(const Delta& d);
  void checkpoint();
  int read();
};
}  // namespace pl0::backend
