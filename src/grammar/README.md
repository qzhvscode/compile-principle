# 文法工具

- **负责人**：A（刘有康）
- **首次交付**：M3
- **方案出处**：实现方案 §5.1；分工 §3-A

## 职责

读取 `grammar/pl0.grammar`，计算 FIRST / FOLLOW / SELECT、LL(1) 预测分析表、LR(0) 项目集与 SLR(1) ACTION/GOTO、FIRSTVT/LASTVT 与算符优先表，报告冲突；生成铁路图（语法图）。

## 约定

- 源文件放在本目录，命名 `snake_case.cpp` / `.hpp`；放进来的 `.cpp` 会被 CMake 自动编进 `libpl0`，无需改 CMakeLists。
- 本模块对外接口写在 `include/pl0/` 中（新增公共头文件要在 PR 里说明），模块内部头文件留在本目录。
- 单元测试写在 `tests/unit/test_grammar.cpp`，端到端用例放 `tests/cases/`。
- 用到的课件算法在代码注释里标出“课件第 x 章 Sxx”，方便报告和答辩对照。

## 当前进度

| 能力 | 文件 | 状态 |
|---|---|---|
| 文法文件解析 | `grammar.cpp` | ✅ 已交付 |
| FIRST / FOLLOW / SELECT | `grammar.cpp` | ✅ 已交付 |
| LL(1) 预测分析表 + 冲突报告 | `ll1.cpp` | ✅ 已交付 |
| LR(0) 项目集与 SLR(1) ACTION/GOTO | `slr_parser.cpp`（解析模块内） | ✅ 已交付 |
| FIRSTVT / LASTVT 与算符优先表 | `opg.cpp` | ✅ 已交付（表达式子文法） |
| 随机程序生成器（按文法、语义合法、种子可复现） | `random_program.cpp` | ✅ 已交付（Q4） |
| 单词级变异器（删除/替换/插入/交换，可复现） | `mutate.cpp` | ✅ 已交付（Q5） |
| 扩展文法 `ref/bool/repeat/for/func/array` | — | ⬜ 待做 |
| 铁路图 | — | ⬜ 待做 |

### 用法

```sh
pl0 grammar                       # 摘要：非终结符数、产生式数、动作数、冲突数
pl0 grammar --first               # FIRST 集
pl0 grammar --follow              # FOLLOW 集
pl0 grammar --select              # 每个产生式的 SELECT 集
pl0 grammar --ll1                 # LL(1) 预测分析表 + 冲突报告
pl0 grammar --grammar=<路径>      # 换一个文法文件
```

实现放在本目录，`src/driver` 只做参数解析与调度。

### 设计要点

- **文法文件是唯一事实来源**。解析出来的非终结符编号按左部首次出现的顺序，
  与 `include/pl0/event.hpp` 锁定的 `NontermId` 逐个对齐（单元测试守着这条）。
- **动作符号 `@name` 在 FIRST/FOLLOW 算法里当 ε**：它不消费终结符，也不影响可空性；
  但它在右部里的**位置**保留着，事件流要按位置发动作（契约 §4）。
  一条产生式可以有多个动作（`'if'` 那条有 `@if_then` 与 `@if_end`）。
- **SELECT(A→α) = FIRST(α) ∪（α 可空时加 FOLLOW(A)）**。
- **冲突只报告、不改表**。本文法应当只报一个冲突：悬空 else
  （`ElseOpt → 'else' Statement | ε`，两者在 `M[ElseOpt][else]` 上相遇）。
  消解办法是教材里的老规矩「else 归最近的 if」，实现上靠优先移进。

### 实测（`pl0 grammar`）

```
非终结符：35 个
产生式  ：69 条
动作符号：26 个
终结符  ：33 个
LL(1) 冲突：1 个
  · ElseOpt 在前瞻符 else 上移进-归约冲突：同一个前瞻符上既要移进 'else'，又要按空产生式归约
```


## 随机程序生成与变异（issue #20 Q4 / Q5）

`random_program.cpp` 按文法产生语义合法的程序：从 `grammar/pl0.grammar` 的产生式
往下展开，展开时同步维护作用域栈，所以**先声明后使用、实参个数正确、除数不是
编译期已知的 0** 三条是生成过程保证的，不靠事后筛选（否则筛选本身可能死循环）。
名字用全局计数器编号，不重名也不遮蔽，避免 S02/S09 告警混进对拍结果。
种子固定则输出逐字节可复现。

`mutate.cpp` 做单词级变异：删除、替换、插入、交换相邻单词，**一次只改一处**，
纯函数 `(文本, 种子) → 文本`，因此任意变体都能按种子复现。切分规则与严格模式
词法器一致（标识符 `字母(字母|数字)*`、整数 `数字+`、双字符运算符 `:= <= >= <>`），
单元测试用全部合法用例逐个比对单词边界。插入时前后都补空格，避免 `1` 前面插 `0`
粘成 `10` 这种「改一处变两处」的情况。

```sh
pl0 fuzz gen    --count=5 --seed=1 [--out=DIR]        # 生成（可落盘）
pl0 fuzz check  --count=10000 --seed=1                 # 四引擎对 1 万程序逐事件对拍
pl0 fuzz mutate tests/cases/m0/arithmetic/prog.pl0 --rounds=100000   # 10 万变体编译
```

`fuzz_command.cpp` 是这三个模式的入口，`src/driver` 只做调度。实测数据见
`docs/report/A/05-parser.md` §5.9.1（1 万程序 0 处不一致）与 §5.10（10 万变体
0 崩溃）。
