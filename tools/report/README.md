# 报告插图生成工具（`tools/report`）

本目录提供课程设计报告全套矢量插图的自动化生成脚本，满足“图表一律由程序生成（独创点⑫）、不放手工截图、黑白打印清晰、纯标准库零网络依赖、逐字节确定性”的工程规范。

## 用法

```sh
python3 tools/report/figures.py --pl0 <pl0 可执行文件路径> [--out docs/report/figures]
```

## 生成产物

1. **`railroad/*.svg`（共 36 张）与 `railroad/index.md`**：调用 `<pl0> grammar --railroad -o <out>/railroad`，从内嵌严格文法生成全部 35 个非终结符的 EBNF 铁路图与核心构型总览 `overview.svg`（长副标题与超宽串联自动折行，A4 160mm 宽下等效字号均 ≥ 6.0 pt）。
2. **阶乘贯穿例（`examples/fact.pl0`）5 张电子版整图（`.svg` + `.dot`）**：调用 `<pl0> dump examples/fact.pl0 --what=parse_tree,ast,annotated_tree,attribute_graph,quad,symtab --profile=advanced --json`，生成 `fact_parse_tree`、`fact_ast`、`fact_annotated_tree`、`fact_attribute_graph`（正交走廊路由，内置 0 边穿节点几何断言）与 `fact_cfg`（最长路径分层，内置 0 边穿块断言）。
3. **阶乘贯穿例 4 张纸质打印版局部插图**：聚焦 `fact` 过程第 6–7 行 `if` 语句子树，生成 `fact_parse_tree_if.svg`、`fact_ast_if.svg`、`fact_annotated_tree_if.svg`、`fact_attribute_graph_if.svg`。
4. **系统架构与端到端运行流程**：程序生成 `architecture.svg` 与 `runtime_flow.svg`。
5. **目录清单**：动态填充真实统计数并写出 `docs/report/figures/README.md`。
