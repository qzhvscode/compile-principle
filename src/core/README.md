# 公共契约实现

- **负责人**：全组（四人共同维护）
- **首次交付**：M0
- **方案出处**：实现方案 §15 M0；分工 §5

## 职责

`include/pl0/` 公共头文件中需要实现体的部分（名字表等）与模块登记表 `modules.cpp`。改编号类内容必须走契约变更流程（见 docs/contracts.md）。

## 约定

- 源文件放在本目录，命名 `snake_case.cpp` / `.hpp`；放进来的 `.cpp` 会被 CMake 自动编进 `libpl0`，无需改 CMakeLists。
- 本模块对外接口写在 `include/pl0/` 中（新增公共头文件要在 PR 里说明），模块内部头文件留在本目录。
- 单元测试写在 `tests/unit/test_core.cpp`，端到端用例放 `tests/cases/`。
- 用到的课件算法在代码注释里标出“课件第 x 章 Sxx”，方便报告和答辩对照。
