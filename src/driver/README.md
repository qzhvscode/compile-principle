# pl0 命令行

- **负责人**：D（金正扬）
- **首次交付**：M1
- **方案出处**：实现方案 §11.1；分工 §3-D

## 职责

子命令表在 `main.cpp`；各子命令实现后把 `handler` 从 nullptr 换成对应函数。driver 只做参数解析与调度，不写编译逻辑。

## 约定

- 源文件放在本目录，命名 `snake_case.cpp` / `.hpp`；放进来的 `.cpp` 会被 CMake 自动编进 `libpl0`，无需改 CMakeLists。
- 本模块对外接口写在 `include/pl0/` 中（新增公共头文件要在 PR 里说明），模块内部头文件留在本目录。
- 单元测试写在 `tests/unit/test_driver.cpp`，端到端用例放 `tests/cases/`。
- 用到的课件算法在代码注释里标出“课件第 x 章 Sxx”，方便报告和答辩对照。

## 从源码导出或运行

在仓库根目录运行以下命令。Windows 使用对应构建目录里的 `pl0.exe`。

```sh
build/debug/bin/pl0 run examples/fact.pl0 --input=3
build/debug/bin/pl0 dump examples/fact.pl0 --what=symtab,xref,quad,backpatch --json -o fact.json
build/debug/bin/pl0 dump examples/fact.pl0 --profile=advanced --what=bottom_up_equal --json
```

第一条输出 `6`。第二条写出带版本号的 JSON，其中 `quad` 按过程分组。第三条输出 `{"version":1,"profile":"advanced","bottom_up_equal":true}`，表示两种独立翻译生成的符号表和四元式相同。

默认 `basic` 可导出 `tokens`、`events`、`symtab`、`xref`、`quad`、`backpatch`、`prov`、`postfix`、`triples`、`indirect_triples`、`pcode`。`advanced` 增加 `reductions`、`backpatch_bottom_up` 和对拍结果 `bottom_up_equal`。`events[].token` 是 `tokens` 数组下标，有来源的 P-code 用 `prov` 关联本次编译中的四元式。编译失败时命令返回 1，`--json` 把诊断写到标准错误，已请求的 `quad` 和 `pcode` 返回空数组。运行时统计使用单独的 `pl0 profile` 子命令。

`run --json` 的 `inputsRead` 只统计成功读取的整数。VM 执行失败时返回 1，标准错误的最后一行给出 `error`、出错前的 `output` 和 `inputsRead`，标准输出为空。`session` 的 `i` 是上一条已执行指令的下标，初值 −1，`pc` 是下一条。`trace` 在执行前打印两者。

常规 `.pl0` 命令默认通过 A 的递归下降引擎（`--parser=rd`）生成事件并交给公共管线。`--parser=ll1`、`slr`、`opg` 选择另外三个引擎，表驱动引擎使用内嵌文法，可从任意目录运行。`rd-a`、`ll1-a`、`slr-a`、`opg-a` 保留为兼容别名，`--parser=strict` 选择原有严格解析器作为对照。

D 的独立递归下降演示使用 `--parser=demo`。默认引擎、`strict` 与 `demo` 都支持无档位的纯文本 `dump --what=quad`，导出的 `.ir` 可重新输入。查看公共四元式或其他中间结果时使用 `--json`。

合入中端的语法树导出后，`--what=parse_tree,ast` 会自动录制所需事件。高级档还支持 `--what=annotated_tree,attribute_graph`。[B 的语法树与属性视图](https://github.com/qzhvscode/compile-principle/pull/16)

## 优化、讲解与手算

```sh
build/debug/bin/pl0 run tests/cases/opt/licm_header/prog.pl0 --input=3 -O2 --remarks
build/debug/bin/pl0 dump tests/cases/opt/licm_header/prog.pl0 --what=quad,opt_quad -O2 --json
build/debug/bin/pl0 explain examples/fact.pl0 --at 6:8 --input=3
build/debug/bin/pl0 explain E2003
build/debug/bin/pl0 quiz examples/fact.pl0 --seed 1 --count 3 --answers
build/debug/bin/pl0 check examples/fact.pl0 --what=quad --answer tests/cases/m0/fact_recursive/expected-quads.md
```

严格源码的 `-O0` 直接生成 P-code。`-O1` 在四元式上做局部优化和死代码删除，`-O2` 还会化简分支并尝试循环不变运算外提。两档随后都走后端的窥孔优化。`quad` 和回填账本保留原始编号，`opt_quad` 使用优化后的编号。`--remarks` 将备注写到标准错误。配合 `--json`，每行一个完整 JSON 对象，优化统计含 `level`、`quads_before`、`quads_after`、`remarks`。另有源码诊断时单独占一行。程序结果写到标准输出。

按位置讲解默认开启高级档。加 `--input` 后还会运行 VM，把与该处有关的实际步号、指令、帧基址和访问地址一同显示。长循环最多展示 2048 条匹配步，超过时显示实际匹配数。阶乘输入 3 时，在第 6 行第 8 列可以看到同一条 `LOD 0,3` 三次读到地址 8、12、16。

自测默认只显示题面。判题用出题时相同的源码、种子、题数与题型，将 `--answers` 换为 `--grade 作答.json`。作答格式为 `{"题号":["B"]}`，题号取自题面。手算支持 `quad|backpatch|symtab|xref|frame|forms`。用 `--what=backpatch --bottom-up` 自动开启高级档。`--answer -` 和 `--grade -` 从标准输入读取，判错时返回 1 并给出差异。
