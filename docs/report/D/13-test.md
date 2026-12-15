# 第 13 章补充　后端测试与性能

金正扬 · 2026 年 12 月 15 日 · 基于主分支 `5bae91e` 与 D 的验收改动

## 13.1 测了哪些程序

按当时 `tests/cases` 下状态为 active 的 `meta.json` 统计，D 分支有 200 个 PL/0 端到端用例，其中 83 个在 runtime 目录。D 新增了 55 个独立程序，包含 46 个正常程序和 9 个运行错误程序。C++ 单元测试有 220 个，按另一套口径统计。

| 端到端预期 | 程序数 | 执行输入组数 | 核对内容 |
|---|---:|---:|---|
| 正常结束 | 144 | 275 | 所有输出行、成功读取的整数个数 |
| 运行时出错 | 19 | 20 | 出错前已输出的值、成功读取数、错误类别和源行 |
| 编译时报错 | 37 | 不执行 | 参考诊断、Wasm 构建失败、无目标文件 |
| 合计 | 200 | 295 | 无差异 |

参考解释器直接执行源码。VM 在 -O0、-O1、-O2 下分别使用静态链和 Display。Node 运行的 Wasm 和 Clang 编译的 LLVM 目标分别在 -O2 下使用静态链和 λ 提升。输入耗尽和非法整数在比较时统一归为输入错误。扩展四元式的数组、引用和函数另做专项测试。

新增用例中，`recursive_shadow` 通过外层过程的形参验证递归返回后的 Display 恢复，输出 2、1、0、0、1、2。`division_in_arg` 在求第二个实参时除零，只能输出主程序先写出的 7，不能进入被调过程。九个运行错误用例的元数据另列已读个数、出错前输出、错误类别和出错行，测试会先核对参考解释器自身。

## 13.2 构建与复测

| 环境 | 配置与结果 |
|---|---|
| macOS arm64 · Apple Clang 17 | Debug、ASan + UBSan 各 17/17。另用 Release 运行含 LLVM 的完整对拍 |
| openEuler arm64 · GCC 12.3.1 | 本地断网容器，Debug 和 Release 各 16/16。含 Node，无 LLVM 专项测试。Debug 将警告视为错误，Release 使用仓库默认警告策略 |
| Windows x64 | LLVM-MinGW 静态交叉编译，检查 PE 架构和导入表。待用 Windows 实机解包运行 |

本机使用 `tools/backend/vm_quality.py` 统计 VM 的 243 次检查，`src/vm/vm.cpp` 行覆盖率为 302/303，分支覆盖率为 216/256。统计只涵盖这个源文件。Linux GCC 12 的 Release 构建在其他模块仍有字符串拼接相关的 -Wrestrict 警告。D 侧修改的符号名生成与测试指令构造已分别通过 -O3 -Werror 编译。

```sh
cmake --preset debug -DPL0_WERROR=ON
cmake --build --preset debug
ctest --preset debug --output-on-failure
cmake --preset release
cmake --build --preset release
python3 tests/backend/differential.py build/release/bin/pl0 --llvm
python3 tests/run_cases.py --coverage
```

## 13.3 长语句序列与执行时间

原版递归下降解析一个分号后递归进入下一段 StatementTail，十万行连续语句会耗尽本机调用栈。改成显式保存入口、逆序发出退出事件后，十万行程序的 P-code 与 LL(1)、strict 逐字节一致。[修复记录](https://github.com/qzhvscode/compile-principle/pull/39)中另有十万条并列语句的事件完整性测试。

在 macOS arm64 上用 Release 编译连续的 write 语句。实参为固定种子 9817 生成的一位整数，文件共 n 行，其中 n−3 条 write 各对应两条指令，另有 JMP、INT、OPR。脚本统计实际 P-code 行数并检查结果。计时含进程启动、读源文件与写出目标文件，运行前已预热。内存为每次脚本运行截至相应规模的子进程峰值。

| 源码行数 | P-code 条数 | 递归下降耗时 | LL(1) 耗时 | 递归下降峰值 | LL(1) 峰值 |
|---:|---:|---:|---:|---:|---:|
| 10,000 | 19,997 | 0.044 秒 | 0.037 秒 | 32.9 MiB | 33.9 MiB |
| 100,000 | 199,997 | 0.397 秒 | 0.414 秒 | 275.0 MiB | 277.4 MiB |
| 1,000,000 | 1,999,997 | 4.631 秒 | 4.849 秒 | 1596.6 MiB | 1521.0 MiB |

执行基准预先编译一份循环求和程序，每轮输出当前部分和。50,000 行输出全部逐行验证，三次中位数分别为 VM 35.5 毫秒、Node/Wasm 92.6 毫秒、LLVM 本机程序 5.1 毫秒。时间包含进程启动和写出，不能据此推出所有程序的执行速度或任意嵌套深度的表现。

```sh
python3 tools/backend/benchmark.py build/release/bin/pl0 --parser rd --seed 9817
python3 tools/backend/benchmark.py build/release/bin/pl0 --parser ll1 --seed 9817
```

[新增用例](../../../tests/cases/runtime/backend) · [差分脚本](../../../tests/backend/differential.py) · [调用与跳链计数](11-vm.md)


## 13.4 合并后补测

在主线 `1feb687` 上加入 D 的运行入口修复。Mac 的 Apple Clang 17 构建另用了独立的 LSP 浮点解析兼容补丁。Release 的 19 项 CTest 全部通过，其中 C++ 单元测试有 242 个。按程序计，差分检查的 207 例含 200 个 PL/0 和 7 个 C−，其中 40 个预期编译失败。其余 167 个程序共运行 304 组输入，283 组正常结束，21 组按预期报错。C− 没有使用 PL/0 参考解释器，比较方法见[多目标核对](targets.md)。

一个容易漏测的例子是[先输出再越界](../../../examples/backend/partial_output.cm)。输入 2 时先输出 7，第 6 行访问数组越界。以前只执行导出的 P-code，漏掉了直接执行 .cm 时 JSON 缺项的问题。现在两条路径共用 `run_vm`，错误结果同时保留 E5000、已输出的 7 和成功读入的 1 个整数。输入 1 时正常输出 7 和 10。

Mac 的 VS Code 扩展宿主测试使用运行包的启动配置。阶乘输入 3，第 6 行设条件 `k == 1`。最内层帧 B=13、SL=0、DL=9，单步到第 7 行后可退回第 6 行。继续运行输出 6，再反向继续，重新命中同一断点。Windows 无开发环境的实机演示仍需单独验收。
