# PL/0 Lens（透镜）

让编译的每一步都看得见。当前交付包含钱梓恒负责的 C++20 中端及用于验证 M1 的前端、目标代码和虚拟机联调实现。完整路线、C01–C25 和团队分工见 [实现方案](../claude版方案/02_课程设计实现方案.md) 与 [分工](../claude版方案/03_四人建议分工.md)。

## 构建与查看证据

在本目录使用支持 C++20 的编译器和 CMake。

~~~powershell
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
~~~

在 PowerShell 中找到 CMake 构建出的命令行程序，从真实源码查看说明—引用表、四元式和回填记录。联调用前端使用递归下降，对词法和语法错误报告首个问题，对语法正确的源码继续收集语义诊断。

~~~powershell
$pl0 = (Get-ChildItem -Path build -Filter pl0.exe -Recurse | Select-Object -First 1).FullName
& $pl0 run examples/arithmetic.pl0
& $pl0 dump examples/arithmetic.pl0 --what=quad,pcode
& $pl0 dump examples/nested.pl0 --what=xref,quad,backpatch,pcode
'3' | & $pl0 run examples/nested.pl0 --trace-vm
~~~

本机 MSYS2 的默认链接返回 116。使用 GCC 14.2 静态链接可构建并运行源码联调程序。

~~~powershell
New-Item -ItemType Directory -Force build | Out-Null
g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -fno-use-linker-plugin -static -municode -I include src/translation.cpp src/source.cpp src/pcode.cpp src/vm.cpp src/main.cpp -o build/pl0.exe
& ./build/pl0.exe dump examples/nested.pl0 --what=xref,quad,backpatch
~~~

## 合规证据进度

| 编号 | 本次可运行证据 | 联调时补齐 |
|---|---|---|
| C06 | 嵌套样例经 CLI 输出声明位置、读写或调用位置和层差 | 接入小组正式前端 |
| C07 | 内层遮蔽、退栈后重新绑定外层、重复声明诊断 | 接入小组正式 Token 接口 |
| C11 | 内层访问主程序变量时 L=2，访问父过程参数时 L=1，VM 轨迹显示实际栈槽 | 交叉复核更多层次与异常帧 |
| C12 | 首形参偏移为 3，实参数量检查，值参修改与调用返回由 VM 测试覆盖 | 确认小组正式调用接口 |
| C13 | 从语法动作产生符号和乘法、加法、输出四元式 | 组员前端的出错恢复协议 |
| C14 | 对分支和循环手算跳转目标，逐项验证回填 | 对拍正式前端产生的四元式 |

## M1 联调验收

CTest 共注册 11 项测试，其中 `m1_arithmetic_cli` 从真实源码验证输出 7，`pcode_integration` 验证十类指令覆盖、嵌套调用、值参隔离、递归、兄弟过程、整数回绕和除零等错误。输入 3 运行嵌套样例，预期标准输出 6，输入 0 时为 0。跟踪输出走标准错误，可与计算结果分开保存。

M0 公共契约待组内确认。M1 的执行验收已通过联调实现。M2 仍需要正式前端的错误恢复、优化验证、报告交付和 C01–C25 的 CI 门禁。详见 [接口草案](docs/contracts.md)。
