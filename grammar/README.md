# PL/0 文法（草案 v1）

[pl0.grammar](pl0.grammar) 按[大纲 EBNF](../docs/language-spec.md#1-严格模式默认逐字实现大纲-ebnf) 展开严格模式。保留各可选分支和重复项。同层过程列表用单项 `ProcItem` 和右递归 `ProcTail`，避免把同一个分号重复解释为内层列表或外层列表的分隔。真正的嵌套过程位于 `ProcItem` 自己的 `Block` 中。

- UTF-8 文件，`#` 开头是注释。`%start Prog` 指定起始规则。`A -> B C | ε` 表示候选式，后续以 `|` 起头的行续接上一非终结符。
- 单引号中的词面是终结符，`IDENT`、`INTEGER`、`EOF` 是词法类别。EOF 是文法显式匹配的单词，LR 表的输入结束标记另行处理。
- 裸名称是非终结符，编号按左部首次出现的顺序从 1 起。`@name` 是无消费动作符号，每种在文件中出现一次，对应 [动作编号表](../docs/contracts.md#4-事件流与语义动作)。表生成读取纯语法时忽略动作，SLR 翻译可把中间动作降为独立 ε 标记。
- `else` 结合最近尚未配对的 `then`。LL(1) 选带 `else` 的候选，SLR 优先移进。算符优先使用表达式投影，去掉可空尾部和动作符号后构造优先关系，输出时仍归一化到公共文法及事件契约。

后续文法工具用此文件生成 FIRST/FOLLOW/SELECT、分析表、铁路图与产生式覆盖信息。`pl0-compat.grammar`、`pl0-ext.grammar` 和 `cminus.grammar` 由后续里程碑起草。
