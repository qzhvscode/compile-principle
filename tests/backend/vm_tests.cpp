// 无外部测试框架。失败时打印该用例名称及实际值。
#include <climits>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>

#include "../../src/vm/vm.hpp"
using namespace pl0::backend;
using std::string;
using std::vector;

static int passed = 0;
static void check(bool ok, const string& name) {
  if (!ok) throw std::runtime_error("失败 " + name);
  ++passed;
}
static Program program(vector<Instruction> code) {
  for (auto& ins : code) ins.line = 17;
  return {code, {}};
}
static vector<int> run(const Program& pg, const string& data = "", VMOptions opts = {}) {
  std::istringstream input(data);
  VM vm(pg, input, opts);
  while (!vm.halted()) vm.step();
  return vm.output;
}
static Program expression(int x, int op, int y) {
  vector<Instruction> code = {{"INT", 0, 3}, {"LIT", 0, x}};
  if (op != 1 && op != 6) code.push_back({"LIT", 0, y});
  code.push_back({"OPR", 0, op});
  code.push_back({"WRT"});
  code.push_back({"OPR"});
  return program(code);
}
static void bad(const Program& pg, const string& why, const string& input = "",
                VMOptions opts = {}) {
  try {
    run(pg, input, opts);
  } catch (const std::runtime_error& e) {
    string text = e.what();
    check(text.find(why) != string::npos && text.find("PC=") != string::npos &&
              text.find("line=17") != string::npos,
          why + " " + text);
    return;
  }
  throw std::runtime_error("未报错 " + why);
}

static Program factorial() {
  auto pg = program({{"JMP", 0, 20}, {"INT", 0, 4},  {"LOD", 0, 3}, {"LIT", 0, 1},  {"OPR", 0, 13},
                     {"JPC", 0, 9},  {"LIT", 0, 1},  {"STO", 1, 4}, {"JMP", 0, 19}, {"INT", 0, 3},
                     {"LOD", 0, 3},  {"LIT", 0, 1},  {"OPR", 0, 3}, {"INT", 0, -4}, {"CAL", 1, 1},
                     {"LOD", 1, 4},  {"LOD", 0, 3},  {"OPR", 0, 4}, {"STO", 1, 4},  {"OPR", 0, 0},
                     {"INT", 0, 5},  {"RED", 0, 3},  {"LOD", 0, 3}, {"LIT", 0, 10}, {"OPR", 0, 12},
                     {"JPC", 0, 29}, {"LIT", 0, 0},  {"WRT"},       {"JMP", 0, 35}, {"INT", 0, 3},
                     {"LOD", 0, 3},  {"INT", 0, -4}, {"CAL", 0, 1}, {"LOD", 0, 4},  {"WRT"},
                     {"OPR"}});
  pg.procs = {{20, 0, 5, "main", {{3, "n"}, {4, "r"}}}, {1, 1, 4, "fact", {{3, "k"}}}};
  return pg;
}

// 根 → 外 → 内；内层给主程序的 x 加一，给直接外层的 x 加十，名字相同而地址不同。
static Program nested() {
  return program({{"JMP", 0, 18}, {"INT", 0, 3}, {"LOD", 2, 3},  {"LIT", 0, 1}, {"OPR", 0, 2},
                  {"STO", 2, 3},  {"LOD", 1, 3}, {"LIT", 0, 10}, {"OPR", 0, 2}, {"STO", 1, 3},
                  {"OPR"},        {"INT", 0, 4}, {"LIT", 0, 9},  {"STO", 0, 3}, {"CAL", 0, 1},
                  {"LOD", 0, 3},  {"WRT"},       {"OPR"},        {"INT", 0, 4}, {"CAL", 0, 11},
                  {"LOD", 0, 3},  {"WRT"},       {"OPR"}});
}

int main() {
  try {
    struct Row {
      int op, x, y, result;
    };
    const Row arithmetic[] = {{1, 1, 0, -1},
                              {1, INT_MIN, 0, INT_MIN},
                              {1, 0, 0, 0},
                              {2, INT_MAX, 1, INT_MIN},
                              {2, -3, 2, -1},
                              {3, INT_MIN, 1, INT_MAX},
                              {3, -3, -2, -1},
                              {4, INT_MIN, -1, INT_MIN},
                              {4, 65536, 65536, 0},
                              {4, -11, -7, 77},
                              {5, -7, 3, -2},
                              {5, 7, -3, -2},
                              {5, INT_MIN, -1, INT_MIN},
                              {6, -7, 0, 1},
                              {6, -6, 0, 0},
                              {6, 1, 0, 1},
                              {6, 0, 0, 0},
                              {7, -7, 3, -1},
                              {7, 7, -3, 1},
                              {7, INT_MIN, -1, 0},
                              {8, 3, 3, 1},
                              {8, 3, 4, 0},
                              {9, 2, 2, 0},
                              {9, 2, 3, 1},
                              {10, -3, 3, 1},
                              {10, 2, 2, 0},
                              {11, 3, 2, 1},
                              {11, 3, 3, 1},
                              {11, 2, 3, 0},
                              {12, 3, 2, 1},
                              {12, 3, 3, 0},
                              {13, 2, 3, 1},
                              {13, 3, 3, 1},
                              {13, 3, 2, 0}};
    for (auto row : arithmetic)
      check(run(expression(row.x, row.op, row.y)) == vector<int>{row.result},
            "OPR " + std::to_string(row.op));
    for (bool display : {false, true}) {
      VMOptions opt;
      opt.display = display;
      int nfact = 1;
      for (int n = 0; n <= 11; ++n) {
        if (n) nfact *= n;
        check(run(factorial(), std::to_string(n), opt) == vector<int>{n > 10 ? 0 : nfact},
              "阶乘 " + std::to_string(n));
      }
      check(run(nested(), "", opt) == vector<int>{19, 1}, "三层嵌套遮蔽");
      auto pg = factorial();
      std::istringstream input("3");
      opt.history = true;
      VM vm(pg, input, opt);
      vector<int> bases, sl, dl, ra, addresses, ks;
      std::set<string> opcodes;
      // C17：I 记录刚执行的 CODE 下标，P 指向下一条。乘法只用 STACK 栈顶两格。
      check(vm.i == -1 && vm.p == 0 && vm.b == 0 && vm.t == -1, "初始寄存器");
      vector<int> products;
      while (!vm.halted()) {
        const int pc = vm.p;
        opcodes.emplace(pg.code.at(pc).name());
        if (vm.p == 2) {
          bases.push_back(vm.b);
          sl.push_back(vm.cell(vm.b));
          dl.push_back(vm.cell(vm.b + 1));
          ra.push_back(vm.cell(vm.b + 2));
          addresses.push_back(vm.b + 3);
          ks.push_back(vm.cell(vm.b + 3));
        }
        if (pc == 17) {
          const int top = vm.t;
          check(vm.b == (products.empty() ? 9 : 5) && top == vm.b + 5, "乘法前 B、T");
          const int product = vm.cell(top - 1) * vm.cell(top);
          vm.step();
          check(vm.p == 18 && vm.t == top - 1 && vm.cell(vm.t) == product, "乘法后 P、T 与栈顶");
          products.push_back(vm.cell(vm.t));
        } else {
          vm.step();
        }
        check(vm.i == pc, "I 对应刚执行的 CODE 下标");
      }
      check(products == vector<int>{2, 6}, "两次乘法的栈顶结果");
      check(vm.inputs_read() == 1, "RED 成功一次");
      check(vm.i == 35 && vm.p == -1 && vm.b == 0 && vm.t == -1, "停机寄存器");
      check(bases == vector<int>{5, 9, 13}, "活动记录基址");
      check(sl == vector<int>{0, 0, 0} && dl == vector<int>{0, 5, 9}, "SL 与 DL");
      check(ra == vector<int>{33, 15, 15}, "RA");
      check(addresses == vector<int>{8, 12, 16} && ks == vector<int>{3, 2, 1}, "运行期地址");
      check(opcodes.size() == 10, "十条指令覆盖");
      check((vm.linkHops == 0) == display, "两种策略跳链计数");
      int end = vm.steps;
      while (vm.back()) {
      }
      check(vm.inputs_read() == 0, "回退恢复输入位置");
      check(
          vm.i == -1 && vm.p == 0 && vm.t == -1 && vm.b == 0 && vm.calls == 0 && vm.output.empty(),
          "完整回退");
      vm.seek(end);
      check(vm.inputs_read() == 1, "重放不重复计数");
      check(vm.output == vector<int>{6} && vm.frames.size() == 1, "输入回放、Display 恢复");
    }
    auto ref = program({{"INT", 0, 4},
                        {"LDA", 0, 3},
                        {"LIT", 0, 42},
                        {"STI"},
                        {"LDA", 0, 3},
                        {"LDI"},
                        {"BND", 42, 42},
                        {"WRT"},
                        {"OPR"}});
    check(run(ref) == vector<int>{42}, "引用与边界");
    // 调用前留返回值槽，返回时保留在 T；实参值的修改限于被调者活动记录。
    auto fun = program({{"JMP", 0, 9}, {"INT", 0, 4}, {"LOD", 0, 3},  {"LIT", 0, 1}, {"OPR", 0, 2},
                        {"STO", 0, 3}, {"LOD", 0, 3}, {"STO", 0, -1}, {"OPR"},       {"INT", 0, 4},
                        {"LIT", 0, 5}, {"STO", 0, 3}, {"INT", 0, 4},  {"LOD", 0, 3}, {"INT", 0, -4},
                        {"CAL", 0, 1}, {"WRT"},       {"LOD", 0, 3},  {"WRT"},       {"OPR"}});
    check(run(fun) == vector<int>{6, 5}, "函数返回与值参不改实参");
    auto get = program({{"INT", 0, 4}, {"RED", 0, 3}, {"LOD", 0, 3}, {"WRT"}, {"OPR"}});
    for (const auto& s : {"1x", "+-3", "2147483648", "-2147483649", "x"}) bad(get, "整数", s);
    check(run(get, "+3") == vector<int>{3}, "带正号输入");
    bad(get, "输入耗尽");
    bad(expression(1, 5, 0), "除数");
    bad(expression(1, 7, 0), "除数");
    bad(program({{"JMP", 0, -1}}), "跳转");
    bad(program({{"LIT", 0, -1}, {"LDI"}}), "间接地址");
    bad(program({{"INT", 0, 3}, {"JPC", 0, 0}}), "下溢");
    bad(program({{"INT", 0, 3}, {"WRT"}}), "下溢");
    bad(program({{"LIT", 0, 5}, {"BND", 0, 4}}), "下标");
    bad(program({{"INT", 0, 4}, {"LOD", 1, 3}}), "层差");
    bad(program({{"INT", 0, 4}, {"LOD", 0, 0}}), "变量地址");
    bad(program({{pl0::Instr{static_cast<pl0::Op>(255), 0, 0}}}), "未知指令");
    bad(program({{"OPR", 0, 98}}), "子码");
    bad(program({{"INT", 0, 3}, {"INT", 0, -1}}), "退栈");
    VMOptions limits;
    limits.maxStack = 16;
    limits.maxSteps = 8;
    limits.maxInputs = 0;
    bad(get, "输入个数", "1", limits);
    bad(program({{"JMP", 0, 0}}), "步数", "", limits);
    bad(program({{"INT", 0, 17}}), "栈溢出", "", limits);
    bad(program({{"INT", 0, 3}, {"CAL", 0, 0}}), "栈溢出", "", VMOptions{false, false, 100, 9, 1});

    auto pg = factorial();
    std::istringstream in("3");
    VM vm(pg, in, VMOptions{false, true});
    while (vm.p != 22) vm.step();
    int before = vm.steps;
    vm.edit(3, 4);
    while (!vm.halted()) vm.step();
    check(vm.output == vector<int>{24}, "改值重放");
    vm.seek(before - 1);
    vm.step();
    check(vm.cell(3) == 4, "跨过改值点重放");
    vm.back();
    check(vm.cell(3) == 0, "改值点回退");
    vm.seek(before + 1);
    vm.back();
    check(!vm.writes.empty() && vm.writes[0] == 3, "反向观察点恢复写地址");

    auto loop = program(
        {{"INT", 0, 4}, {"LOD", 0, 3}, {"LIT", 0, 1}, {"OPR", 0, 2}, {"STO", 0, 3}, {"JMP", 0, 1}});
    VM stepper(loop, in, VMOptions{true, true});
    while (stepper.steps < 3100) stepper.step();
    for (int n : {3100, 2000, 1200, 768, 257, 22, 0, 3088}) {
      stepper.seek(n);
      check(stepper.steps == n && (n < 5 || stepper.cell(3) == (n - 5) / 5 + 1), "周期快照跳转");
    }
    std::cout << "VM: " << passed << " checks passed\n";
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
