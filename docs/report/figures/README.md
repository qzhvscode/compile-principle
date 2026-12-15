# 报告自动生成插图目录（`docs/report/figures`）

本目录全部矢量图均由程序自动生成（独创点⑫，零手工截图、零外部依赖、黑白打印可读、逐字节确定性），重新生成命令：

```sh
python3 tools/report/figures.py --pl0 <pl0 可执行文件路径> --out docs/report/figures
```

## 插图清单与对应章节

| 文件 | 内容说明 | 对应章节 | 来源 |
|---|---|---|---|
| [architecture.svg](architecture.svg) | PL/0 Lens 系统总体架构图（多前端、事件/溯源总线、中端、优化、多目标后端与工具链） | 第 3 章 系统设计 | `tools/report/figures.py` |
| [runtime_flow.svg](runtime_flow.svg) | 端到端编译与运行流程图（含 `PL/0` / `C-` 双管线、`basic` / `advanced` 分流及 `-O0/-O1/-O2`） | 第 3 章 系统设计 | `tools/report/figures.py` |
| [railroad/overview.svg](railroad/overview.svg) 及 [railroad/index.md](railroad/index.md) | 严格 PL/0 文法 EBNF 铁路图全集（36 张 SVG：全部 35 个非终结符独立图 + 核心构型总览） | 第 2 章 语言定义、第 5 章 语法分析 | `pl0 grammar --railroad` |
| [fact_parse_tree.svg](fact_parse_tree.svg)（[.dot](fact_parse_tree.dot)） | 阶乘贯穿例（`examples/fact.pl0`）具体分析树（252 节点） | 第 5 章 语法分析 | `pl0 dump --what=parse_tree` |
| [fact_ast.svg](fact_ast.svg)（[.dot](fact_ast.dot)） | 阶乘贯穿例抽象语法树 AST（49 节点，含 SymId 绑定） | 第 5、6 章 语法与语义 | `pl0 dump --what=ast` |
| [fact_annotated_tree.svg](fact_annotated_tree.svg)（[.dot](fact_annotated_tree.dot)） | 阶乘贯穿例带注释分析树（挂载 185 条属性实例） | 第 6 章 语义分析与属性文法 | `pl0 dump --what=annotated_tree` |
| [fact_attribute_graph.svg](fact_attribute_graph.svg)（[.dot](fact_attribute_graph.dot)） | 阶乘贯穿例属性依赖与回填 DAG（185 属性、151 边） | 第 6、7 章 属性文法与回填 | `pl0 dump --what=attribute_graph` |
| [fact_cfg.svg](fact_cfg.svg)（[.dot](fact_cfg.dot)） | 阶乘贯穿例主程序 `demo` 与递归过程 `fact` 四元式基本块与控制流图 | 第 7、8 章 中间代码与优化 | `pl0 dump --what=quad,symtab` |
