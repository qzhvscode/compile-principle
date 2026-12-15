# 金正扬的 D 后端

仓库根目录构建、测试和运行：

```sh
cmake --preset debug -DPL0_WERROR=ON
cmake --build --preset debug
ctest --preset debug
build/debug/bin/pl0 run examples/fact.pl0 --input=3
build/debug/bin/pl0 trace examples/backend/factorial.ir --input=3
```

Windows 在相同目录使用 `pl0.exe`。常规 `run` 从标准输入读整数。
输入 3 输出 6，递归帧基址为 5、9、13，参数 k 的地址为 8、12、16。
36 条指令的参考输出见 [阶乘 P-code](evidence/factorial-pcode.txt)。
[算术](../../../tests/cases/m1/write_expr)、[递归阶乘](../../../tests/cases/runtime/fact_recursive)和[除零](../../../tests/cases/errors/vm_div_zero)已登记为 active。

|用途|入口|
|---|---|
|报告统稿|[第 10 章 存储分配与目标代码](10-codegen.md)、[第 11 章 解释执行与多目标](11-vm.md)、[第 13 章 D 的测试数据](13-test.md)|
|A、B、C 联调|[C++ 公共 Module 转换](../../../src/backend/README.md)、[文本四元式格式](接口与联调.md)|
|运行时与代码生成|[VM](vm.md)、[Wasm / LLVM 与非局部访问](targets.md)|
|答辩|[个人报告](金正扬_D后端报告.docx)、[代码讲解稿](答辩讲解.txt)、[阶乘第 34 步](evidence/递归阶乘_第34步.png)|
|调试和在线面板|[操作说明](debug.md)、[离线面板](../../../dap/panel/index.html)、[调试扩展源码](../../../dap)|
|复测|[后端回归脚本](../../../tests/backend)、[随机与性能工具](../../../tools/backend)|

严格 PL/0 源码已接入小组的词法、语义和四元式管线。`run`、`build` 和源码调试从同一个 `Module` 生成 P-code。用 `dump --what=symtab,xref,quad,backpatch --json` 可以重现四份 M0 工作台基准。高级档用 `--what=bottom_up_equal` 查看两种翻译的对拍结果。完整命令见[命令行用法](../../../src/driver/README.md)。

无档位的纯文本 `dump --what=quad` 输出 D 的文本四元式。B 的原型也可以导出带 PC 和源位置的 P-code，直接交给 `pl0 exec`。数组、引用参数和函数返回可用公共 `Module` 或 `.ir` 验证，严格 PL/0 源码沿用原文法。`.ir` 入口的 `-O1/-O2` 打开 D 的窥孔优化。严格 `.pl0` 源码还会在生成指令前运行 C 的四元式优化器。[原型对拍步骤](../../../src/backend/README.md)

分发包内双击 **演示.html**，可切换阶乘输入，比较静态链、Display 和 λ 提升。前两种展示打包时 VM 的实际输出与静态链跳数，λ 提升由浏览器就地执行 Wasm。第二个例子展示 C 的循环优化在 D 的 VM 上的收益。输入 3 时三档都输出 6，`-O0/-O1/-O2` 的 VM 步数依次为 94、94、70。乘法移到循环前，四元式总数仍是 11。

`evidence` 的覆盖率、模糊测试和性能文件以及 Word 报告记录 12 月 12 日个人版实测，报告中的短路径沿用当时的目录。当前仓库以本页路径、PR 的测试记录和 CI 检查为准。CI 通过的 Windows / Linux 构建在 Actions 运行页可以下载包含 CLI、样例、调试扩展与离线面板的压缩包。

## 验收版运行包

在本机先构建 Release，然后执行 `python3 tools/backend/package_release.py build/release/bin/pl0 build/pl0.zip`。Windows 原生构建传入 `pl0.exe`。已有同版本的 Windows 交叉编译文件时可加 `--windows-exe 路径/pl0.exe`，这时演示数据由本机版生成，需在 Windows 再复测。

Windows 课堂演示先完整解压，双击 `DEMO.cmd`。按 1 后键入 3 并回车，看到阶乘结果 6。按任意键返回，再按 2 看三个实际地址 8、12、16。3 对比静态链与 Display，4 对比循环优化，5 演示错误定位，6 打开离线回放，0 退出。前五项现场调用 `bin\pl0.exe`，不依赖 Python、Node 或 VS Code。

Windows 原生打包时会从包外调用 `DEMO.cmd --test`，通过标准输入传 3，核对五组结果。有 Node 时再从包内 VSIX 提取适配器并运行调试协议测试。只用脚本不能覆盖 VS Code 窗口里的 F5 操作。

进入解压后的目录。macOS / Linux 执行 `./self-check.command`，Windows 双击 `self-check.cmd`。依次检查 5 的阶乘为 120、优化后的循环输出 6、两次忽略函数返回值后原变量仍为 7。成功显示 `3/3 PASS`。这三项便于现场检查，完整回归见[测试与性能](13-test.md)。

原生打包会额外解压到含中文和空格的临时目录，在该目录执行自检。交叉打包只校验压缩包完整性。现场可用下列输入复测，Windows 把 `./bin/pl0` 换成 `.\bin\pl0.exe`。

| 演示 | 在运行包内执行 | 预期 |
|---|---|---|
| 内层过程访问主程序变量 | `./bin/pl0 run examples/backend/outer_access.pl0 --json` | 输出 42，静态链共跳 4 次 |
| 人为缩小栈限额 | `./bin/pl0 run examples/backend/stack_limit.pl0 --max-stack=32` | 第 4 行出现 E5000，去掉限额后输出 1 |
| C− 出错前的输出 | `./bin/pl0 run examples/backend/partial_output.cm --input=2 --json` | 第 6 行越界，错误 JSON 仍保留 `output=[7]` 和 `inputsRead=1` |

发布脚本先在目标目录内生成临时 ZIP，通过检查后才替换成品。运行 `python3 tests/backend/package_release.py build/release/bin/pl0` 可以验证自检失败不会留下新包或破坏旧包。Windows 使用 `pl0.exe`。
