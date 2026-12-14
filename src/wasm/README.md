# WebAssembly 后端

- **负责人**：D（金正扬）
- **首次交付**：M4
- **方案出处**：实现方案 §9.7；分工 §3-D

## 职责

四元式 → `.wat`，活动记录放线性内存影子栈或 λ 提升；Node.js 与浏览器运行；进入四方差分（独创点⑦）。

## 约定

- 源文件放在本目录，命名 `snake_case.cpp` / `.hpp`；放进来的 `.cpp` 会被 CMake 自动编进 `libpl0`，无需改 CMakeLists。
- 本模块对外接口写在 `include/pl0/` 中（新增公共头文件要在 PR 里说明），模块内部头文件留在本目录。
- 单元测试写在 `tests/unit/test_wasm.cpp`，端到端用例放 `tests/cases/`。
- 用到的课件算法在代码注释里标出“课件第 x 章 Sxx”，方便报告和答辩对照。

`emit_wasm.cpp` 同时输出 WAT 和 Wasm 二进制。浏览器与 Node 运行方式见 [多目标后端](../../docs/report/D/targets.md)。
