# 中间代码与回填

- **负责人**：B（钱梓恒）
- **首次交付**：M1
- **方案出处**：实现方案 §7；分工 §3-B

## 职责

四元式生成（`include/pl0/quad.hpp`）、newtemp/emit、makelist/merge/backpatch 与回填账本；自上而下、自下而上两套回填动作；逆波兰、三元式、间接三元式导出。

## 约定

- 源文件放在本目录，命名 `snake_case.cpp` / `.hpp`；放进来的 `.cpp` 会被 CMake 自动编进 `libpl0`，无需改 CMakeLists。
- 本模块对外接口写在 `include/pl0/` 中（新增公共头文件要在 PR 里说明），模块内部头文件留在本目录。
- 单元测试写在 `tests/unit/test_ir.cpp`，端到端用例放 `tests/cases/`。
- 用到的课件算法在代码注释里标出“课件第 x 章 Sxx”，方便报告和答辩对照。
