# 假想栈式机

- **负责人**：D（金正扬）
- **首次交付**：M1
- **方案出处**：实现方案 §10；分工 §3-D

## 职责

CODE/STACK、I/T/B/P、`base(L)`；十条指令严格按大纲语义；运行时错误带源行号；`--trace-vm`；Display 执行模式；可逆执行（独创点⑧）与性能剖析。

## 约定

- 源文件放在本目录，命名 `snake_case.cpp` / `.hpp`；放进来的 `.cpp` 会被 CMake 自动编进 `libpl0`，无需改 CMakeLists。
- 本模块对外接口写在 `include/pl0/` 中（新增公共头文件要在 PR 里说明），模块内部头文件留在本目录。
- 单元测试写在 `tests/unit/test_vm.cpp`，端到端用例放 `tests/cases/`。
- 用到的课件算法在代码注释里标出“课件第 x 章 Sxx”，方便报告和答辩对照。

VM 的步进、静态链与 Display 执行模式、快照和回放见 [指令与调试说明](../../docs/report/D/vm.md)。
