# JSON 导出格式

> 负责人：B 钱梓恒。状态：**未开始**（M0 起草）。契约 §10。

`pl0 dump --what=... --json` 与 `--json` 诊断输出的字段定义。LSP、在线工作台、报告图表生成都只读这些 JSON，不直接依赖 C++ 内部结构。

计划覆盖：`tokens`、`events`、`symtab`、`xref`、`quad`、`backpatch`、`cfg`、`dag`、`pcode`、`trace`、`diagnostics`、`prov`。

每个对象都带 `prov` 字段（溯源编号），每个位置都用 `{"line":…, "col":…}`。
