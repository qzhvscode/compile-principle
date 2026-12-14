# 文法工具

- **负责人**：A（刘有康）
- **首次交付**：M3
- **方案出处**：实现方案 §5.1；分工 §3-A

## 职责

读取 `grammar/pl0.grammar`，计算 FIRST / FOLLOW / SELECT、LL(1) 预测分析表、LR(0) 项目集与 SLR(1) ACTION/GOTO、FIRSTVT/LASTVT 与算符优先表，报告冲突；生成铁路图（语法图）。

## 约定

- 源文件放在本目录，命名 `snake_case.cpp` / `.hpp`；放进来的 `.cpp` 会被 CMake 自动编进 `libpl0`，无需改 CMakeLists。
- 本模块对外接口写在 `include/pl0/` 中（新增公共头文件要在 PR 里说明），模块内部头文件留在本目录。
- 单元测试写在 `tests/unit/test_grammar.cpp`，端到端用例放 `tests/cases/`。
- 用到的课件算法在代码注释里标出“课件第 x 章 Sxx”，方便报告和答辩对照。
