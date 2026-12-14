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

`ModuleLayout::owners` 用符号编号关联其**声明所在的过程**。主帧编号为 0，主帧符号可省，形参由过程的 `params` 自动定位。同层兄弟过程可以有相同名字的局部量，声明层和帧偏移不足以区分，所以嵌套过程及其局部量由 B 在遍历作用域时填这个表。`sources` 用四元式的 `ProvId` 关联源码区间。精确用法与手写算术、分支、嵌套用例见 `tests/unit/test_backend.cpp`。

公共适配器识别现有 `QOp`，包括 `Label/Enter/Nop/Jz`，保留形参次序及已分配的槽位。
数组、引用、函数返回等独立扩展可从 `.ir` 接入；内部 BND 只用于数组边界检查。
