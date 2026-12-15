# 存储分配与 P-code 生成

- **负责人**：D（金正扬）
- **首次交付**：M1
- **方案出处**：实现方案 §9.1–§9.6；分工 §3-D

## 职责

活动记录、帧大小、调用约定 `INT 0,3 → 实参 → INT 0,-(3+k) → CAL`、层差、四元式 → 十条 P-code、标号两遍定址、源码映射表、窥孔优化；三种非局部访问策略（独创点⑥）。

## 约定

- 源文件放在本目录，命名 `snake_case.cpp` / `.hpp`；放进来的 `.cpp` 会被 CMake 自动编进 `libpl0`，无需改 CMakeLists。
- 本模块对外接口写在 `include/pl0/` 中（新增公共头文件要在 PR 里说明），模块内部头文件留在本目录。
- 单元测试写在 `tests/unit/test_backend.cpp`，端到端用例放 `tests/cases/`。
- 用到的课件算法在代码注释里标出“课件第 x 章 Sxx”，方便报告和答辩对照。

## 接入方式

链接仓库的 `pl0core`。对已回填的公共 `pl0::Module`，在 `module.hpp` 调用
`pl0::backend::compile_module(module, layout)`，返回可执行的 `Program`。
`Program::code` 中的正常指令直接复用公共 `pl0::Instr` 的 F、L、A，同时保存四元式编号、源行和 `ProvId`。
行号未知时为 0。文本 P-code 可选的第六列保存溯源编号，旧三列、五列格式均可读。

帧直接按公共 `Symbol::scope` 归属，同层兄弟过程可以各有同名、同偏移的局部量。`ModuleLayout::sources` 是可选的源码位置表。测试见 `tests/unit/test_backend.cpp`。

跳转按本函数从 0 起的 `QuadIndex` 回填，保留 `Label` 标记的读取；指向标记的跳转落到后面第一条可执行指令。手算阶乘用例直接使用 B 的两张四元式表生成指令并运行。
数组、引用和函数返回可经公共 `Module` 或独立 `.ir` 接入。数组使用 BND 检查边界。带 `retval` 的函数始终预留 B−1，忽略结果时由调用者释放。见 `tests/unit/test_ir_ext.cpp` 和 `tests/unit/test_backend.cpp`。

## 用 B 的原型直接测 D 的 VM

两条命令在仓库根目录运行。`B_PL0` 指向从 `prototype/pl0-lens` 构建的可执行文件。

```sh
"$B_PL0" dump prototype/pl0-lens/examples/nested.pl0 --what=pcode > build/nested.pcode
build/debug/bin/pl0 exec build/nested.pcode --input=5
```

此样例累加 1 到 5，输出 15。原型清单的每行是 `PC OP L,A 行:列`，D 检查地址连续并保留源行。算术、嵌套调用和递归阶乘也可用 [原型对拍脚本](../../tests/backend/prototype_compare.py) 一次跑完。
