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

`backend_commands.cpp` 接入 run、build、exec、dump（quad / pcode）、trace、debug、session 和 profile。当前 .pl0 演示入口为 src/backend/strict_source.cpp，核心后端也直接接受公共 Module 或 .ir，与独立前端的接入点见 [后端说明](../backend/README.md)。
