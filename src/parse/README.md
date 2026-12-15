# 语法分析（四引擎）

- **负责人**：A（刘有康）
- **首次交付**：M1
- **方案出处**：实现方案 §3.2、§5.2–§5.4；分工 §3-A

## 职责

递归下降（M1 先做）、表驱动 LL(1)、SLR(1)、算符优先四个引擎，全部发出 `include/pl0/event.hpp` 定义的同一事件序列（独创点①）；出错处理与代价最小错误修复（独创点⑩）。

## 约定

- 源文件放在本目录，命名 `snake_case.cpp` / `.hpp`；放进来的 `.cpp` 会被 CMake 自动编进 `libpl0`，无需改 CMakeLists。
- 本模块对外接口写在 `include/pl0/` 中（新增公共头文件要在 PR 里说明），模块内部头文件留在本目录。
- 单元测试写在 `tests/unit/test_parse.cpp`，端到端用例放 `tests/cases/`。
- 用到的课件算法在代码注释里标出“课件第 x 章 Sxx”，方便报告和答辩对照。

## 当前进度

| 引擎 | 文件 | 状态 |
|---|---|---|
| ① 递归下降 | `recursive_descent.cpp` | ✅ 已接上主线（PR：a/rd-parser） |
| ② 表驱动 LL(1) | `ll1_parser.cpp` | ✅ 已接上主线（本分支，与①对拍逐条相同） |
| ③ SLR(1) | `slr_parser.cpp` | ✅ 已接上主线（本分支，与①对拍逐条相同） |
| ④ 算符优先 | `opg_parser.cpp` | ✅ 已接上主线（本分支，与①对拍逐条相同） |

### ① 递归下降（已交付）

`RecursiveDescentParser` 实现 `pl0::ParserEngine`（`include/pl0/parser_engine.hpp`）：

```cpp
pl0::parse::RecursiveDescentParser parser;
auto result = pipeline::compile_source(source, parser, {.record_events = true});
```

命令行入口：`pl0 dump <file> --what=events --parser=rd-a`，
与默认的表驱动严格解析器**产出逐字节相同**的事件流（用来对拍）。

设计要点：

- **手写而非查表**。每个非终结符一个函数，直接 match 终结符。
  如果照着 `explain::event_productions()` 的产生式表走，它就退化成表驱动引擎的
  复制品，对拍（独创点①）就失去了意义。两份独立实现必须给出同一串事件。
- **事件锚点**（契约 §4）：Enter 锚在超前词起点；Exit 锚在本规则最后一个真实单词的
  终点（没消费单词时锚在 Enter 的锚点）；Action 锚在上一真实单词的终点。
- **悬空 else 自然就对了**：递归下降自顶向下，`else` 总是被最近的那个 if 拿走。
- **错误处理**：失败的语句按逆序闭合产生式，在语句同步集处继续。SLR 通过 Statement GOTO 恢复，无法归约完整语法树时由文法预测重放部分事件。
  出错后继续分析（合规 C09）留给「代价最小错误修复」那一步，届时先与主审确认事件流契约。

验收（`tests/unit/test_parse.cpp`）：

- `tests/cases/m0/` 下 4 份 `expected-events.txt` **逐字节相同**（`EventRecorder` 录制）；
- `EventValidator` **零违规**；
- 四元式与 `expected-quads.md` 一致，送 D 的 VM 运行输出正确；
- 与主线表驱动严格解析器的事件流**逐条相同**（对拍第一对）。

### ② 表驱动 LL(1)（已交付）

`LL1Parser` 同样实现 `pl0::ParserEngine`，但与引擎①是**两份独立实现**：

- 引擎①手写「一个非终结符一个函数」，候选式选择是手写的 `if (lookahead == 'if') …`；
- 引擎②用 `src/grammar/` 的 FIRST/SELECT 算出的预测分析表，`M[A][a]` 查表选候选式，
  统一的显式栈推进。两者事件流相同，才能证明「事件流是语法树的函数」。

命令行入口：`pl0 dump <file> --what=events --parser=ll1-a`。

设计要点：

- **边分析边发事件**（与引擎①同构），不需要建树再重放。建树→规范先序重放
  留给自底向上的引擎③ SLR(1) 与引擎④ 算符优先（见 `tree.hpp`）。
- **悬空 else 归最近的 if**：预测表只报悬空 else 一个冲突，实现上靠「优先移进」
  消解（`else` 的候选在 `ElseOpt` 上优先于 ε），与递归下降天然一致。
- **错误挂起**：查表失败时若该非终结符可空（`Grammar::nullable`），退回空产生式
  继续，把错误延迟到更具体的终结符不匹配处。这样与递归下降报**同一条首条诊断**
  （例如缺 `end` 时两个引擎都报 2007 而不是一个报 2001）。

验收（`tests/unit/test_parse_engines.cpp`）：

- 4 份 M0 基准：与引擎①事件流**逐条相同**（对拍第二对），且与 `expected-events.txt` 逐字节相同；
- 5 个语法错误用例：与引擎①**同一条首条诊断**（编号、行列一致）；
- 悬空 else 归最近的 if；文法加载失败时报错不崩。

### ③ SLR(1)（已交付）

`SLRParser` 实现 `pl0::ParserEngine`，是**自底向上**的 LR 分析器，与引擎①②是第三份独立实现：

- 引擎①②自顶向下，进入/离开非终结符时按自上而下的顺序发 Enter/Exit；
- 引擎③先归约最内层产生式、再归约外层，事件顺序是反的。所以它归约时把事件
  **攒进子树**（`TreeNode`，`tree.hpp`），整棵树归约完成后按规范先序重放成事件流
  （`EventReplayer`）。四份独立实现的事件流可以逐条 diff（独创点①）。

命令行入口：`pl0 dump <file> --what=events --parser=slr-a`。

设计要点：

- **SLR(1) 表**：LR(0) 项目集规范族（`closure` / `go`）+ FOLLOW 集提供归约前瞻；
  增广文法 `S' -> Prog`；移进-归约冲突按「移进优先」消解（悬空 else 归最近的 if）。
- **动作符号是 ε**：建表时把动作符号（`@name`）从产生式右部剥离（不占符号栈位置，
  不消费输入），归约时按原文法产生式（含动作）重放。这是 SLR 建表的关键——LR(0)
  项目集的「点」只该停在真正的文法符号上。
- **建树→重放**：归约时把右部子树和动作攒成非终结符子树，得到 Prog 后按规范先序
  重放。动作的位置、锚点规则只有 `tree.hpp` 一套实现，四个引擎因此逐条相同。

验收（`tests/unit/test_parse_engines.cpp`）：

- 4 份 M0 基准：与引擎①事件流**逐条相同**（对拍第三对），且与 `expected-events.txt` 逐字节相同；
- 悬空 else 归最近的 if；文法加载失败时报错不崩。
- 契约（docs/contracts.md §5.9）：对合法输入比较「种类、编号、范围、词法内容」，
  忽略指针与溯源编号（prov）；错误输入的逐事件对拍需同一恢复策略，M0 不提供分析
  引擎实现，故错误诊断一致性由「代价最小错误修复」（a/repair）另行负责。

### ④ 算符优先（已交付）

`OPGParser` 实现 `pl0::ParserEngine`，是**表达式子分析器**（实现方案 §5.2）：

- 非表达式部分（语句、块、声明等）与引擎①（递归下降）相同；
- **表达式部分**用**算符优先**算法：`ops_`（运算符栈）+ `operands_`（运算数栈），
  每一步只看「栈顶运算符 vs 超前运算符」在 `src/grammar/opg.hpp` 算出的优先关系表里
  的关系 —— `⋖` 移进、`⋗` 归约；减到最后一个运算符后按 `⋗` 依次归约完。优先级由
  **表**决定，不是把「先乘除后加减」写死在调用结构里。

命令行入口：`pl0 dump <file> --what=events --parser=opg-a`。

设计要点：

- **左递归子文法**（`E -> E+T | T`，`T -> T*F | F`，`F -> (E) | IDENT | INTEGER`）上算
  FIRSTVT/LASTVT 与优先关系表（教材第 5 章 S31–S72）。严格文法是消除左递归后的右递归
  形式，运算符被封装成非终结符（AddOp/MulOp），不适合直接套算符优先三条规则——这就是
  contracts.md §5.9「OPG 的表达式必须映射回严格文法」。
- **归约即建树**：归约产物是左递归子文法的 `E/T` 节点；为与递归下降逐字一致，归约时把
  运算项**追加到严格文法右递归链（AddTail/MulTail）的链尾**，得到严格文法的树，再用
  `tree.hpp` 的 `EventReplayer` 按规范先序重放。
- **一元 +/- 分离**：一元符号属于 `SignOpt`（表达式最前），不放进子文法。否则一元与二元
  共用同一个 `TokenKind`，`+ ⋖ *` 与 `* ⋖ +` 会打架，优先关系表无法自洽。
- **括号走递归**：`Factor -> '(' Exp ')'` 在因子层递归调用 `buildExp`（教材 S32 的写法），
  因此 `≐` 关系不进运算符栈；表只用于二元运算符之间的 `⋖ / ⋗` 判定。
- **边界超前词**：子树重放（表达式）时，空的 ε 节点（空 MulTail/AddTail）的 Enter
  锚点需锚在「树外下一个词」的起点，`EventReplayer::set_boundary` 补上这个信息。

> 复核记录（issue #20）：初版把表达式写成了「按 Exp/Term/Factor 递归下去」——树搭对了、
> 事件流也对拍得上，但 `OpgTable` 一次都没被查询，算符优先名不副实。现在改成上面这套
> 「运算符栈 + 优先关系表决定移进/归约」，表真正在起作用；`tests/unit/test_opg.cpp`
> 同时断言了表的条目（`+ ⋖ *`、`* ⋗ +`、`+ ⋗ +` 左结合等）与解析结果。

验收（`tests/unit/test_parse_engines.cpp`、`tests/unit/test_opg.cpp`）：

- 4 份 M0 基准：与引擎①事件流**逐条相同**（对拍第四对），且与 `expected-events.txt` 逐字节相同；
- 含优先级、括号、一元符号、条件与实参的表达式：与引擎①事件流逐条相同；
- 悬空 else 归最近的 if；文法加载失败时报错不崩。
- `src/grammar/opg.hpp` 的 FIRSTVT/LASTVT 与优先关系表是独立的文法工具产出
  （`src/grammar/README.md` 列出的「表达式部分的 FIRSTVT/LASTVT 与算符优先关系表」）。

## 产生式覆盖率（合规 C02 的证据）

`coverage.hpp/.cpp` 的 `ProductionCoverage` 是一个 `EventSink`：Enter 压栈、
Exit 时按「子节点槽序列」在 `explain::event_productions()` 里找唯一匹配的产生式并计数。
因为只依赖规范事件流，**与用哪个引擎无关**——四个引擎的覆盖结果必然相同。

```bash
pl0 coverage tests/cases/*/*/prog.pl0          # 合并统计，只列未覆盖的
pl0 coverage tests/cases/*/*/prog.pl0 --all    # 逐条列计数
```

语法有错的程序只走了半条事件流，**单独跳过、不并入统计**（否则负例会污染覆盖率）。
当前语料 198 个程序（其中 31 个有语法错误被跳过）：69/69 产生式、0 次未匹配 Exit。缺口补全的记录见
`tests/cases/grammar/coverage_full`（多常量、多过程、`<>`、`>=`、一元 `+`）。

## 代价最小错误修复（独创点⑩）

`repair.hpp/.cpp`：在第一条错误附近（默认前后各 3 个单词）枚举单词级编辑
（插入 / 删除 / 替换），**每个候选都真的重新分析一遍**，按
「剩余错误 → 代价（插 1 / 替 2 / 删 3）→ 改完能走多远」排序；
一步改不好再叠加一步（`--max-cost`，默认 2）。插入时自动补空格，避免 `:`+`=` 粘成 `:=`。

```bash
pl0 fix bad.pl0 --limit=3 --window=3 --max-cost=2
```

只做词法/语法层：修完的源码还要再过 `pl0 dump` 看语义诊断。
