# 文法文件（负责人 A：刘有康）

`pl0.grammar` 是语法的**唯一事实来源**（实现方案 §5.1）：由大纲 EBNF 改写成 BNF，并标出语义动作符号的位置。
FIRST/FOLLOW/SELECT、LL(1) 表、SLR(1) 表、算符优先表、铁路图都由 `src/grammar/` 从这里生成，报告中的文法与代码永远一致。

计划文件：

| 文件 | 内容 | 里程碑 |
|---|---|---|
| `pl0.grammar` | 严格模式（大纲 EBNF 逐字转写） | M0 初稿 |
| `pl0-compat.grammar` | 兼容模式差异 | M3 |
| `pl0-ext.grammar` | 扩展语法 | M4 |
| `cminus.grammar` | C−（报告模板附录） | M4 |

语法格式在 M0 契约会上确定（建议：`A -> B C | ε`，动作符号写作 `@name`）。
