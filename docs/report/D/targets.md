# 从同一程序生成三个目标

在项目根目录执行。这里的 `build/debug/bin/pl0` 是已经构建的命令行程序。

```sh
build/debug/bin/pl0 build examples/fact.pl0 --target=wat  -o fact.wat
build/debug/bin/pl0 build examples/fact.pl0 --target=wasm -o fact.wasm
node tools/backend/targets_node.mjs fact.wasm --stats
```

在终端按提示输入 `3`，输出 `6`。也可以直接双击 `tools/backend/targets_browser.html`，选择 `fact.wasm`，输入 `4`，点击「运行」，应得到 `24`。浏览器读取本地文件，无需安装 WebAssembly 工具链。每次运行新建模块实例。

```sh
build/debug/bin/pl0 build examples/backend/captures.ir --target=llvm --nonlocal=lambda -o captures.ll
clang -O2 captures.ll tools/backend/targets_runtime.c -o captures
./captures
```

输出两行 `3`、`6`。LLVM 文本使用 opaque pointer 语法，可用 Clang 17 或更新版本编译。`tools/backend/targets_runtime.c` 提供输入、输出和错误处理。

## 按代码讲解

1. `src/backend/backend.cpp` 先确定过程、活动记录和跳转位置，把四元式变成 P-code。三个目标使用相同的过程入口、变量偏移和源码行号。
2. `src/backend/targets.cpp、src/wasm/emit_wasm.cpp 和 src/llvm/emit_llvm.cpp` 的 `layout` 确定过程边界。启用 λ 提升时，它从跨层变量指令收集「声明层、偏移」。若子过程需要一个外层变量，调用者也要能取得它的地址，所以沿调用关系补充这些参数，直到集合稳定。
3. `selectInstructions` 按跳转入口划分基本块；`Select::instruction` 将每个块里的 P-code 翻译为整型运算、内存读写和直接函数调用。普通模式通过 SL 找外层变量；λ 提升模式将外层变量的地址作为额外参数传入，内层的写入可以改变原变量。函数的第一个参数始终是当前帧基址。
4. `WasmModule::emit` 把每个过程生成为一个 WebAssembly 函数。局部变量、活动记录和实参区放在线性内存。块间跳转使用块编号与 `loop`，块内运算直接使用 Wasm 指令。WAT 文本与 WASM 二进制共用同一次指令发射。Node 和浏览器均由宿主引擎执行这个模块。
5. `LLVM::emit` 把同一组块写成 LLVM 基本块、条件分支、直接调用和对整型数组的访问。LLVM 再将这些指令编译成本机机器码。以 32 位加减乘的低位作为结果，除法先检查除零，单独处理最小负数除以 −1。

## 非局部访问对比

`examples/backend/captures.ir` 的 inner 同时修改 main 的 sum 和 outer 的 seen，并递归调用自己。执行下列命令就能复测。

```sh
build/debug/bin/pl0 profile examples/backend/captures.ir --nonlocal=chain
build/debug/bin/pl0 profile examples/backend/captures.ir --nonlocal=display
build/debug/bin/pl0 build examples/backend/captures.ir --target=wasm --nonlocal=lambda -o lifted.wasm
node tools/backend/targets_node.mjs lifted.wasm --stats
```

|策略|执行的 P-code 对应步数|调用次数|沿静态链的步数|传入的额外捕获参数|输出|
|---|---:|---:|---:|---:|---|
|静态链|76|4|20|0|3、6|
|Display|76|4|0|0|3、6|
|λ 提升|76|4|0|7|3、6|

Display 的调用与返回要保存、恢复相应词法层的入口。λ 提升在四次调用中共传了七个引用。步数按原始 P-code 统计，可以跨目标比较；原生机器指令数由运行平台决定。

## 验证与边界

```sh
python3 tests/backend/targets_check.py build/debug/bin/pl0
```

该脚本在临时目录真正生成和执行 WebAssembly、LLVM 本机程序，与同份源程序的 VM 输出对拍。覆盖两种编译策略、递归、引用参数、数组、函数返回、整数回绕、负数整除以及错误行号。浏览器实测单独使用本地 Chrome 加载上述 HTML 页面。

真实目标使用 65,536 个 32 位栈单元，每次执行最多 1,000,000 步。合法编译器输出的深递归也受宿主引擎原生调用栈限制；测试极深递归、反向调试时使用 C++ VM。目标文件中的源映射保存 PC 和行号，I/O 和算术异常会报告位置。浏览器和 Node 的程序输出按 int32 逐行显示。

### 深递归的实际差异

`tests/backend/targets_depth.ir` 从 n 逐次减到 0 再返回。macOS ARM64、Node 26.15.0、Apple Clang 17 (`-O2`) 实测如下。表中给的是这些输入的实际结果，宿主可用调用栈和具体生成的程序会影响更深输入。

|输入 n|C++ VM|Node WebAssembly|LLVM 本机程序|
|---:|---|---|---|
|5,000|输出 5000|输出 5000|输出 5000|
|10,000|输出 10000|触发宿主调用栈限制，输出错误位置|输出 10000|
|20,000|触发 65,536 单元栈限制|触发宿主调用栈限制|触发 65,536 单元栈限制|

本机测试还核对了错误分支：除零、数组下标、输入失败、直接变量超出已占用栈、间接地址超出当前栈，三种目标均停在相同源行。编译器生成的规范 P-code 用例是跨目标对拍的共同输入。带 `.proc` 的汇编才提供真实目标所需的函数边界，手写损坏 SL/DL/RA、跨过程跳转等不属于可移植中间表示。

## 按用例库复测

在仓库根目录使用 Python 3 和 Node，安装支持 opaque pointer 的 Clang 后可加 `--llvm`。

```sh
python3 tests/backend/differential.py build/debug/bin/pl0 -k fact_recursive
python3 tests/backend/differential.py build/release/bin/pl0 --llvm
```

脚本读取 `tests/cases` 下的 active 用例。编译错误核对参考诊断、Wasm 构建失败和无目标文件。可执行用例检查输出序列、成功读入数、运行错误类别与源行。VM 遍历三档优化和两种寻址方式，Wasm 与 LLVM 各跑静态链和 λ 提升两种方式，均为 -O2。输入耗尽和非法整数归为同一类输入错误。参考解释器尚不支持的参数会报告失败，以免把漏测当作通过。CTest 在找到 Node 时运行不含 LLVM 的版本。

主分支加入 C− 后，脚本用 `lang=cminus` 或 `.cm` 识别这些用例，不把 C− 源码送入 PL/0 解释器。正常程序先核对用例给定的预期输出，再以 -O0 的静态链结果为基准，在 -O0、-O1、-O2 上比较静态链和 Display。每种组合都核对直接执行源码的 `run` 与导出 P-code 后的 `exec`，包括出错前的输出和成功读入数。C− 的 Wasm 和 LLVM 目标只跑支持的静态链模式。编译失败核对错误编号，运行失败比较出错位置、错误类型及此前输入输出。仅复测 C− 用 `-k cminus`。
