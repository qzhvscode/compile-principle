// 测同一条计数循环的实际取指速度。结果由 tools/vm_quality.py 连同平台信息记录。
#include <chrono>
#include <iomanip>
#include <iostream>
#include <sstream>

#include "../../src/vm/vm.hpp"
using namespace pl0::backend;
int main() {
  Program pg{
      {{"JMP", 0, 11}, {"INT", 0, 3},  {"LOD", 1, 3},      {"LIT", 0, 1},  {"OPR", 0, 2},
       {"STO", 1, 3},  {"LOD", 1, 3},  {"LIT", 0, 100000}, {"OPR", 0, 10}, {"JPC", 0, 10},
       {"OPR"},        {"INT", 0, 4},  {"CAL", 0, 1},      {"LOD", 0, 3},  {"LIT", 0, 100000},
       {"OPR", 0, 10}, {"JPC", 0, 18}, {"JMP", 0, 12},     {"LOD", 0, 3},  {"WRT"},
       {"OPR"}},
      {}};
  for (bool useDisplay : {false, true}) {
    VMOptions opt;
    opt.display = useDisplay;
    opt.maxSteps = 3000000;
    std::istringstream input;
    VM vm(pg, input, opt);
    const auto start = std::chrono::steady_clock::now();
    while (!vm.halted()) vm.step();
    double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (vm.output != std::vector<int>{100000}) return 1;
    std::cout << (useDisplay ? "display" : "static") << " steps=" << vm.steps
              << " calls=" << vm.calls << " link-hops=" << vm.linkHops
              << " peak-stack=" << vm.peakStack << " seconds=" << std::fixed << std::setprecision(4)
              << seconds << " instr/sec=" << static_cast<long long>(vm.steps / seconds) << '\n';
  }
}
