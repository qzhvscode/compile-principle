# PL/0 文法（草案 v1）

[pl0.grammar](pl0.grammar) 按[大纲 EBNF](../docs/language-spec.md#1-严格模式默认逐字实现大纲-ebnf) 展开严格模式。保留各可选分支和重复项。同层过程列表用单项 `ProcItem` 和右递归 `ProcTail`，避免把同一个分号重复解释为内层列表或外层列表的分隔。真正的嵌套过程位于 `ProcItem` 自己的 `Block` 中。

- UTF-8 文件，`#` 开头是注释。`%start Prog` 指定起始规则。`A -> B C | ε` 表示候选式，后续以 `|` 起头的行续接上一非终结符。
- 单引号中的词面是终结符，`IDENT`、`INTEGER`、`EOF` 是词法类别。EOF 是文法显式匹配的单词，LR 表的输入结束标记另行处理。
- 裸名称是非终结符，编号按左部首次出现的顺序从 1 起。`@name` 是无消费动作符号，每种在文件中出现一次，对应 [动作编号表](../docs/contracts.md#4-事件流与语义动作)。表生成读取纯语法时忽略动作，SLR 翻译可把中间动作降为独立 ε 标记。
- `else` 结合最近尚未配对的 `then`。LL(1) 选带 `else` 的候选，SLR 优先移进。算符优先使用表达式投影，去掉可空尾部和动作符号后构造优先关系，输出时仍归一化到公共文法及事件契约。

后续文法工具用此文件生成 FIRST/FOLLOW/SELECT、分析表、铁路图与产生式覆盖信息。`pl0-compat.grammar`、`pl0-ext.grammar` 和 `cminus.grammar` 由后续里程碑起草。

## C− 文法

[cminus.grammar](cminus.grammar) 采用 [Issue #20 的定稿](https://github.com/qzhvscode/compile-principle/issues/20)。
`%terminal '词面' 种别名` 只在当前文件中改变种别匹配。`==`、`!=` 和 `=` 对应 `Eq`、`Ne` 和
`Assign`，`NUM` 对应 `Integer`。每个候选独占一行，其 `# BNF` 注释列出原规则和候选号。
`~` 表示共享结构，实际覆盖在区分候选的产生式上计数。

| 原规则 | 改写 |
| --- | --- |
| 1 | `Program` 保留声明列表，显式匹配 EOF。 |
| 2、8、29 | 声明、形参、实参列表用首项加右递归尾部。 |
| 3、4、6 | `Declaration` 统一匹配 `TypeSpec IDENT`，`DeclTail` 根据首符区分变量与函数。标量和数组的 `VariableTail` 同时供全局和局部声明使用。 |
| 5 | `TypeSpec` 仍为 `int` 或 `void`。 |
| 7、9 | `Params` 按类型提取公共前缀，`VoidTail` 判定 `void` 代表空形参表或形参类型。`ArrayMark` 区分标量与 `[]` 形参。 |
| 10、13、14、16 | 保留复合语句、五种语句类型、空表达式语句及 `while`。 |
| 11、12 | 局部声明和语句列表消除左递归，保留空列表。 |
| 15 | `ElseOpt` 提取公共前缀，查表冲突时优先匹配 `else`，使其归最近的 `if`。 |
| 17 | `ReturnTail` 按分号或表达式区分两种返回。 |
| 18 | `Expression → SimpleExpression AssignTail`，`AssignTail → '=' Expression \| ε`。赋值保持右结合，非左值的语法超集留给 C− 语义阶段报 E3003。 |
| 19、26、27 | `Factor` 先匹配名称、整数或括号表达式。`FactorTail` 区分调用、下标访问和简单变量。 |
| 20、21 | `CompareTail` 提取比较表达式的公共前缀，保留六种关系运算。 |
| 22、24 | 加法和乘法消左递归为 `AddTail`、`MulTail`，归约动作放在右操作数之后、尾部递归之前，以支持左结合。 |
| 23、25 | 加法保持 `+ -`，乘法保持 `* /`。 |
| 28 | `Args` 仍允许空实参表。 |

唯一的 LL(1) 冲突为 `M[ElseOpt, else]`。使用以下命令更新内嵌文法。

~~~sh
python3 tools/embed_grammar.py --source grammar/cminus.grammar --output src/cminus/cminus_grammar_text.inc --delimiter CMINUS
~~~
