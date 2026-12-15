# 报告自动生成插图目录（`docs/report/figures`）

本目录全部矢量图均由程序自动生成（独创点⑫，零手工截图、零外部依赖、黑白打印可读、逐字节确定性），重新生成命令：

```sh
python3 tools/report/figures.py --pl0 <pl0 可执行文件路径> --out docs/report/figures
```

> **排版使用说明**：
> - **纵向单页 A4 直接插图**（正文宽 160 mm 下页高 ≤ 230 mm 且等效字号 ≥ 6.0 pt）：全部单张语法图（`railroad/<规则名>.svg`）及 4 张 `fact_*_if.svg` 局部子图；
> - **横向页面排版**（建议在 Word/PDF 中使用横向页面，等效字号 ≥ 6 pt）：`architecture.svg`、`runtime_flow.svg`、`fact_cfg.svg`；
> - **仅供电子版放大查阅**：`railroad/overview.svg`（核心构型总览，纸质打印版请使用单张语法图）以及 4 张 `fact_*.svg` 完整整图。

## 一、系统设计与控制流图（建议横向页面排版）

| 文件 | 内容说明与排版建议 | 对应章节 | 来源 |
|---|---|---|---|
| [architecture.svg](architecture.svg) | PL/0 Lens 系统总体架构图（建议在 Word/PDF 中横向页面排版，等效字号 ≥ 6 pt） | 第 3 章 系统设计 | `tools/report/figures.py` |
| [runtime_flow.svg](runtime_flow.svg) | 端到端编译与运行流程图（建议在 Word/PDF 中横向页面排版，等效字号 ≥ 6 pt） | 第 3 章 系统设计 | `tools/report/figures.py` |
| [fact_cfg.svg](fact_cfg.svg)（[.dot](fact_cfg.dot)） | 阶乘贯穿例（`examples/fact.pl0`）2 个函数（`demo`、`fact`）四元式基本块与控制流图（建议在 Word/PDF 中横向页面排版，等效字号 ≥ 6 pt） | 第 7、8 章 中间代码与优化 | `pl0 dump --what=quad,symtab` |

## 二、严格 PL/0 文法 EBNF 铁路图

| 文件 | 内容说明与排版建议 | 对应章节 | 来源 |
|---|---|---|---|
| [railroad/index.md](railroad/index.md) 及 `railroad/<规则名>.svg`（35 张） | 全部 35 个非终结符独立 EBNF 铁路图（纵向 A4 160 mm 宽等效字号均 ≥ 8.21 pt，适合纸质打印版直接插图） | 第 2 章 语言定义、第 5 章 语法分析 | `pl0 grammar --railroad` |
| [railroad/overview.svg](railroad/overview.svg) | 核心构型合并总览图（**仅供电子版总览查阅，纸质打印版请使用单张语法图**） | 第 2、5 章（电子版） | `pl0 grammar --railroad` |

## 三、阶乘贯穿例纸质打印版局部插图（单页 A4 直接打印）

| 文件 | 内容说明（数据实时取自本次 `pl0 dump`） | 对应章节 |
|---|---|---|
| [fact_parse_tree_if.svg](fact_parse_tree_if.svg) | `fact` 过程第 6 行 `if` 条件（`k <= 1`）与 `then` 分支（`r := 1`）具体分析树（展开 41 节点，单页 A4 可打印） | 第 5 章 语法分析 |
| [fact_ast_if.svg](fact_ast_if.svg) | `fact` 过程第 6–7 行 `if` 语句抽象语法树局部图（18 个语义节点，单页 A4 可打印） | 第 5、6 章 语法与语义 |
| [fact_annotated_tree_if.svg](fact_annotated_tree_if.svg) | `fact` 过程第 6 行 `if` 条件与 `then` 分支带注释分析树（展开 41 节点，挂载 37 条属性，单页 A4 可打印） | 第 6 章 语义分析与属性文法 |
| [fact_attribute_graph_if.svg](fact_attribute_graph_if.svg) | `fact` 过程 `if` 语句控制流回填属性依赖子图（7 属性、6 边，含 2 条回填边，单页 A4 可打印） | 第 6、7 章 属性文法与回填 |

## 四、阶乘贯穿例电子版完整全图（含对应 `.dot` 源码，仅供电子版查阅）

| 文件 | 内容说明（数据实时取自本次 `pl0 dump`） | 对应章节 |
|---|---|---|
| [fact_parse_tree.svg](fact_parse_tree.svg)（[.dot](fact_parse_tree.dot)） | 完整具体分析树（252 个节点） | 第 5 章 语法分析 |
| [fact_ast.svg](fact_ast.svg)（[.dot](fact_ast.dot)） | 完整抽象语法树 AST（49 个节点，含 SymId 绑定） | 第 5、6 章 语法与语义 |
| [fact_annotated_tree.svg](fact_annotated_tree.svg)（[.dot](fact_annotated_tree.dot)） | 完整带注释分析树（252 节点，挂载 185 条属性） | 第 6 章 语义分析与属性文法 |
| [fact_attribute_graph.svg](fact_attribute_graph.svg)（[.dot](fact_attribute_graph.dot)） | 完整属性依赖与回填 DAG（185 属性、151 边，含 6 条回填边，孤立属性分列于附注区） | 第 6、7 章 属性文法与回填 |
