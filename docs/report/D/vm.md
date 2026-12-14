# 假想机与运行时调试（金正扬）

## 1. 先看一次调用

使用 examples/backend/factorial.ir，输入 3。主程序的 n 和 r 放在偏移 3 和 4。主程序先执行 INT 0,5，此时 B=0，T=4。调用 fact(3) 时先占三个连接单元，把 3 压栈，再把 T 退回到 4。CAL 从 T+1 建新帧，所以第一个 fact 的 B 是 5。被调者执行 INT 0,4，刚写进去的实参仍在 STACK[8]。

| 活动 | B | SL | DL | RA | k 的地址 | k 的值 |
|---|---:|---:|---:|---:|---:|---:|
| main | 0 | 0 | 0 | −1 | — | — |
| fact(3) | 5 | 0 | 0 | 33 | 8 | 3 |
| fact(2) | 9 | 0 | 5 | 15 | 12 | 2 |
| fact(1) | 13 | 0 | 9 | 15 | 16 | 1 |

这张表由 tests/backend/vm_tests.cpp 对方案 §9.5 的 36 条指令逐步核对。在 fact(1) 中，LOD 0,3 读 13+3，STO 1,4 则沿 SL 到 0 再写地址 4。OPR 0,0 用 DL 恢复调用者基址，用 RA 恢复指令地址，所以内层返回到 fact(2) 继续乘 2。

## 2. 从头看 src/vm/vm.cpp

VM 持有只读指令区 CODE 和整数栈 STACK。p 指向下一条指令，i 保存最近一次成功执行的指令地址，通过 CODE[i] 取得指令内容。t 指向栈顶，b 指向当前帧。初值 p=0、t=−1、b=0，根帧预置 SL=0、DL=0、RA=−1。

base(L) 从 b 出发走 L 次静态链。启用 Display 后，这个函数直接读 display[当前代码层−L]。CAL 把新基址写到对应层，把该层原来的表项存在 Frame 中；返回时复原，以支持同一层递归。级别来自实际的 CAL 层差，因此没有名字和调试信息的汇编也能执行。

step() 取 CODE[p]，默认下一地址为 p+1。普通算术在表达式栈顶完成，跳转和返回改写下一地址。程序入口的 INT 建立活动记录；CAL 前后对栈顶的临时调整保留内存中的实参。过程的局部变量由代码生成器在入口置零。返回值槽在 B−1，函数返回后它正好留在调用者栈顶。

| 指令 | 读写与寄存器变化 |
|---|---|
| LIT 0,a | T 加一，把 a 放在栈顶 |
| OPR 0,a | 子码 0 恢复 P、B 并令 T=旧 B−1；1 和 6 在栈顶原位取负、判奇；其余子码取栈顶两个数并压回一个结果 |
| LOD L,a | 压入 STACK[base(L)+a] |
| STO L,a | 将栈顶写回 STACK[base(L)+a] 并出栈 |
| CAL L,a | 从 T+1 起写 SL、DL、RA，更新 B，跳到 a；由被调者的 INT 调整 T |
| INT 0,a | T 加 a；负数回收位置，栈顶上方的值仍保留供调用约定使用 |
| JMP 0,a | 直接令 P=a |
| JPC 0,a | 取出栈顶条件；零时令 P=a |
| RED L,a | 读一个 32 位有符号十进制整数，直接写到变量槽 |
| WRT 0,0 | 输出栈顶整数并出栈 |

扩展 LDA 压入变量地址，LDI 把栈顶地址换为该地址的值。STI 先取栈顶的值，再取它下面的地址，写内存后两个单元一起出栈。BND 检查栈顶下标在两个端点之间且保留它，供下一条指令计算元素地址。

加减乘使用宽整数中间结果，按 C++20 整数转换规则取低 32 位。除法向零截断，先提升到 64 位，因此 INT_MIN / −1 也可以正确回绕。越界、除零、非法输入或耗尽限额会抛出带 PC 和源行号的异常。

## 3. 如何向后执行

普通运行只保留当前状态。调试时每个成功步骤记一个 Delta，包含旧寄存器、被改写的单元、栈与输出长度，以及发生调用或返回时需要恢复的帧信息。back() 从最后一个写入逆序撤销。读入的值缓存在 inputs 中，回退同时回退输入游标；回放 RED 用缓存，回放 WRT 根据当时的栈顶重建输出。

每 256 步做一次完整快照，保留初始状态和最近八个周期快照。seek(n) 从不晚于 n 的最近快照恢复，再执行到 n。edit(addr,value) 修改运行中的数据，并丢弃修改点之后的历史；之前的断点仍能回退。SL、DL、RA 禁止从编辑变量接口改写。

普通运行的内存由栈高水位、活动帧数和输出长度决定。调试记录还会随成功执行的步数增长，maxSteps 给出上限。linkHops 计数包含 CAL 求静态链及变量访问；peakStack 是成功指令执行期间见过的最大 T+1。完整基准参数与同机结果见 evidence/vm-quality.txt。

## 4. 验证

用 Python 3 运行 `python3 tools/backend/vm_quality.py`。脚本先用 AddressSanitizer 与 UndefinedBehaviorSanitizer 跑断言，再用 llvm-profdata / llvm-cov 统计 vm.cpp 的行和分支覆盖率，最后用优化构建测试同一段 P-code 的两种执行方式。覆盖率只针对该源文件，速度只反映报告记录的机器。若只需功能验收，在仓库根目录构建后运行 `ctest --preset debug -R backend.vm` 即可。

tests/backend/vm_tests.cpp 覆盖十条指令、算术边界、带符号除法、递归三帧、嵌套遮蔽、值参、函数返回值、间接寻址、输入错误、资源上限、回退与改值重放。verify 输出中的 checks 是实际执行的断言次数，其中两种访存模式分别核对了不同输入。

前端模糊测试入口在 tests/backend/fuzz_frontend.cpp。运行 `python3 tools/backend/fuzz_frontend.py` 会复制已有 PL/0 示例作为种子，执行一万轮覆盖率引导变异；每次执行最多 512 条 VM 指令。Linux 可使用自带 libFuzzer 的 Clang，缺少该运行库的 Apple Clang 可通过 LIBFUZZER_ARCHIVE 指向自行编译的同版本静态库。真实运行摘要见 evidence/frontend-fuzz.txt。

吞吐量另测三档真实源文件，用 `python3 tools/backend/benchmark.py build/debug/bin/pl0` 重新生成。执行速度比较用预先生成的 P-code、Wasm、LLVM 目标，在同一输入下验证从第一行到最后一行的输出，并报告包括进程启动和输出耗时的三次中位数。GitHub Actions 分别在 Linux 和 Windows 上运行回归，再构建 Release 并验证阶乘。每个平台的运行包包含该平台的可执行文件和 VSIX。此次本地 Linux 构建与测试输出单独保存在 evidence/linux.txt。

兄弟过程互调可运行 `pl0 run examples/backend/siblings.ir --input=4`，结果为 1；输入 3 结果为 0。此例通过四元式接口送入两个互相调用的同层过程，区分后端调用约定与源语言声明的可见性。输入 0 到 10 在静态链与 Display 两个模式下共核对了 22 次。
