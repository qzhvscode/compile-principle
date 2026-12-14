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

常规 `.pl0` 命令通过 `StrictParser` 将公共产生式转成解析事件，交给 `pipeline::compile_source`。入口可按 `ParserEngine` 接口换成 A 的分析器。`--parser=rd` 保留 D 的独立递归下降演示。无档位、无 `--json` 的 `dump --what=quad` 仍输出可重新输入的文本 `.ir`。`.ir` 和 `.pcode` 继续使用原来的后端入口。

合入中端的语法树导出后，`--what=parse_tree,ast` 会自动录制所需事件。高级档还支持 `--what=annotated_tree,attribute_graph`。[B 的语法树与属性视图](https://github.com/qzhvscode/compile-principle/pull/16)
