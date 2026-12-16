# 第 2 章　语言定义、语法图与运行语义

> 负责人：钱梓恒（B）。对应合规条目：**C01**、**C02**、**C03**、**C11**、**C12**、**C18**。
> 本章定义与 [docs/language-spec.md](../../language-spec.md)、[grammar/pl0.grammar](../../../grammar/pl0.grammar) 及 [include/pl0/token.hpp](../../../include/pl0/token.hpp) 严格保持一致；C− 前端细节另见 A 侧专题材料 [../A/06-cminus.md](../A/06-cminus.md)。

## 2.1 严格 PL/0 的 EBNF 定义与文法结构

默认模式逐字实现课程教学大纲的严格 PL/0 EBNF：

```ebnf
<prog>      → program <id> ; <block>
<block>     → [<condecl>] [<vardecl>] [<proc>] <body>
<condecl>   → const <const> {, <const>}
<const>     → <id> := <integer>
<vardecl>   → var <id> {, <id>}
<proc>      → procedure <id> ( [<id> {, <id>}] ) ; <block> {; <proc>}
<body>      → begin <statement> {; <statement>} end
<statement> → <id> := <exp>
            | if <lexp> then <statement> [else <statement>]
            | while <lexp> do <statement>
            | call <id> [( <exp> {, <exp>} )]
            | <body>
            | read ( <id> {, <id>} )
            | write ( <exp> {, <exp>} )
<lexp>      → <exp> <lop> <exp> | odd <exp>
<exp>       → [+|-] <term> {<aop> <term>}
<term>      → <factor> {<mop> <factor>}
<factor>    → <id> | <integer> | ( <exp> )
<lop>       → = | <> | < | <= | > | >=
<aop>       → + | -
<mop>       → * | /
<id>        → [A-Za-z][A-Za-z0-9]*
<integer>   → [0-9]+
```

该大纲方言与经典 Wirth PL/0 存在若干容易混淆的差异，本组在文法与测试用例中均按大纲严格落实：常量定义使用 `:=`（而非 `=`）；`const` 与 `var` 声明末尾无分号；程序结尾无句点 `.`；过程头必须带圆括号且支持值参列表；多个过程之间以 `;` 分隔，末尾过程后无分号；`if` 支持可选 `else`（按“最近未配对 `then`”消解悬空 `else`）；`<body>` 至少含一条语句（不允许空 `begin end`）。

仓库唯一事实来源 `grammar/pl0.grammar` 将上述 EBNF 改写为无左递归的严格 BNF，共含 **35 个非终结符、69 条产生式、26 个语义动作符号、33 个文法终结符**（含 `EOF`）。实跑 `pl0 coverage` 扫描 `tests/cases/` 全部 198 个 `.pl0` 程序（其中 31 个含词法/语法错误跳过），产生式覆盖率达到 **69/69**。

## 2.2 程序自动生成的语法图（铁路图）

报告语法图全部由 `pl0 grammar --railroad` 从内嵌严格文法自动还原 EBNF 重复环 `{ ... }` 与可选旁路 `[ ... ]` 生成，保证与代码逐条同步。以下展示 6 张核心构型语法图（全部 35 张单张独立语法图索引见 [../figures/railroad/index.md](../figures/railroad/index.md)，电子版合并总览见 [../figures/railroad/overview.svg](../figures/railroad/overview.svg)）：

![程序 Prog 语法图](../figures/railroad/Prog.svg)

![分程序 Block 语法图](../figures/railroad/Block.svg)

![过程声明 ProcItem 语法图](../figures/railroad/ProcItem.svg)

![语句 Statement 语法图](../figures/railroad/Statement.svg)

![条件 Condition 语法图](../figures/railroad/Condition.svg)

![表达式 Exp 语法图](../figures/railroad/Exp.svg)

## 2.3 种别码表（34 个严格 PL/0 种别码 + 7 个 C− 追加种别码）

严格模式在 `include/pl0/token.hpp` 中锁定 0–33 共 **34 个** `TokenKind` 种别码（发布后顺序不可变动），C− 在末尾依次追加 34–40 共 **7 个**种别码（总计 41 个有效种别码，`Count_ = 41`）：

| 编号 | 枚举名 | 词面 / 类别 | 所属范围 | 编号 | 枚举名 | 词面 / 类别 | 所属范围 |
|---:|---|---|---|---|---|---|---|
| 0 | `Eof` | 文件结束（零宽） | 严格 PL/0 | 21 | `Star` | `*` | 严格 PL/0 |
| 1 | `Error` | 词法错误占位 | 严格 PL/0 | 22 | `Slash` | `/` | 严格 PL/0 |
| 2 | `Ident` | 标识符（属性为 `NameId`） | 严格 PL/0 | 23 | `Eq` | `=`（C− 复用为 `==`） | 严格 PL/0 |
| 3 | `Integer` | 整数（0–2147483647） | 严格 PL/0 | 24 | `Ne` | `<>`（C− 复用为 `!=`） | 严格 PL/0 |
| 4 | `KwProgram` | `program` | 严格 PL/0 | 25 | `Lt` | `<` | 严格 PL/0 |
| 5 | `KwConst` | `const` | 严格 PL/0 | 26 | `Le` | `<=` | 严格 PL/0 |
| 6 | `KwVar` | `var` | 严格 PL/0 | 27 | `Gt` | `>` | 严格 PL/0 |
| 7 | `KwProcedure` | `procedure` | 严格 PL/0 | 28 | `Ge` | `>=` | 严格 PL/0 |
| 8 | `KwBegin` | `begin` | 严格 PL/0 | 29 | `Assign` | `:=`（C− 复用为 `=`） | 严格 PL/0 |
| 9 | `KwEnd` | `end` | 严格 PL/0 | 30 | `LParen` | `(` | 严格 PL/0 |
| 10 | `KwIf` | `if` | 严格 PL/0 | 31 | `RParen` | `)` | 严格 PL/0 |
| 11 | `KwThen` | `then` | 严格 PL/0 | 32 | `Comma` | `,` | 严格 PL/0 |
| 12 | `KwElse` | `else` | 严格 PL/0 | 33 | `Semicolon` | `;` | 严格 PL/0 |
| 13 | `KwWhile` | `while` | 严格 PL/0 | 34 | `KwInt` | `int` | C− 追加 |
| 14 | `KwDo` | `do` | 严格 PL/0 | 35 | `KwVoid` | `void` | C− 追加 |
| 15 | `KwCall` | `call` | 严格 PL/0 | 36 | `KwReturn` | `return` | C− 追加 |
| 16 | `KwRead` | `read` | 严格 PL/0 | 37 | `LBracket` | `[` | C− 追加 |
| 17 | `KwWrite` | `write` | 严格 PL/0 | 38 | `RBracket` | `]` | C− 追加 |
| 18 | `KwOdd` | `odd` | 严格 PL/0 | 39 | `LBrace` | `{` | C− 追加 |
| 19 | `Plus` | `+` | 严格 PL/0 | 40 | `RBrace` | `}` | C− 追加 |
| 20 | `Minus` | `-` | 严格 PL/0 | — | — | — | — |

## 2.4 共用运行语义

C++ 假想栈式机 VM、Python 参考解释器（`oracle/pl0ref`）、WebAssembly 与 LLVM IR 后端共同遵守以下运行语义：

| 语义项 | 统一约定 | 实现依据 |
|---|---|---|
| 整数表示 | 32 位有符号补码，加减乘按补码回绕（不陷入异常） | 允许循环优化外提与跨平台一致 |
| 除法与取余 | 向零截断；`INT_MIN / -1` 按补码回绕；除数为 0（或取余右操作数为 0）报栈式机运行时错误 **`E5000`** 并附 `PC` 与源行号 | `src/vm/vm.cpp`、`tests/cases/errors/vm_div_zero` |
| `odd e` | 判定 `e mod 2 ≠ 0`（负奇数亦为真） | 与 `OPR 0,6` 一致 |
| 参数求值与传递 | 严格 PL/0 全部为值参，实参从左到右求值并依次放入新帧偏移 `B+3...` | 契约 §8 与 `tests/cases/runtime/value_params` |
| 词法作用域与非局部访问 | 最近嵌套作用域，静态链（或 Display）按层差 `调用层 − 声明层` 定位外层活动记录；过程名在过程头即登记进父作用域，支持自递归、不支持前向声明 | 契约 §5、`tests/cases/runtime/three_levels` |
| 未初始化变量 | 主程序与过程局部变量每次进入过程时清零为 `0`（不覆盖已压入的实参槽） | 后端过程入口置零代码 |
| 输入输出 | `read` 接受空白分隔的带可选正负号 32 位十进制整数，遇耗尽/格式错误/越界报 `E5000`；`write` 每个表达式输出一行十进制整数 | 便于三方差分逐行比对 |

## 2.5 第二源语言 C− 概览

在完整支持严格 PL/0 的基础上，本系统另行实现了报告模板附录中的 **C− 语言**，通过独立前端与语义翻译（`src/cminus/`）产出与 PL/0 共享的 `pl0::Module` 四元式表示，从而复用同一后端栈式机、Wasm 与 LLVM IR 目标：

- **词法与文法（PR #33）**：独立手写 DFA 支持跨行块注释 `/* ... */` 与 6 个关键字（`else if int return void while`）；29 条原 BNF 规则改写为无左递归形式（62 个候选分支 100% 覆盖），预测表唯一冲突同样为悬空 `else`（移进优先），详见 [../A/06-cminus.md](../A/06-cminus.md)；
- **存储模型与内置函数（PR #35、#37、#40）**：采用“两层模型”——合成主程序（`proc 0, level 0`）持有全部全局变量与全局数组，所有 C− 函数声明在第 0 层、函数体为第 1 层（无嵌套函数）；支持一维数组（`SymKind::Array` + 运行时越界检查 `BND` 触发 `E5000`）、数组形参按地址传递（复用 `SymKind::RefParam`）与 `int` 函数返回值（活动记录 `B−1` 返回值槽）；预置 `int input(void)` 与 `void output(int x)`；
- **专用语义错误码**：在共享 `E3001–E3009` 之外追加 `E3010`（数组/类型声明与访问错误）、`E3011`（函数返回值与控制流返回错误）、`E3012`（入口必须是末尾的 `void main(void)`），见 `tests/cminus/sema/*.cm`（29 个负例）；
- **CLI 与边界**：命令行自动识别 `.cm` 扩展名（或 `--lang=cminus`），支持 `run`、`build`、`trace`、`dump`、`explain`；当前 C− 仅支持 `basic` 档位（传 `--profile=advanced` 明确报错）。优化器按函数粒度判断是否跳过：仅含数组、指针、返回值等扩展四元式（或带结果 `Call`）的函数整体跳过；不含扩展四元式的 C− 函数照常参与优化。

## 2.6 `basic` 档位与 `advanced` / 扩展界限表

| 维度 | `basic` 档位（默认严格模式） | `advanced` 档位与扩展能力 |
|---|---|---|
| 源语言语法 | 严格 PL/0 大纲 69 条产生式（以及 C− `.cm`） | PL/0 扩展（`--ext=...`）与兼容模式（`--compat`）尚未在前端开放 |
| 解析引擎 | 默认递归下降 `rd`，可切 `--parser=ll1\|slr\|opg\|strict` | 同左（四引擎事件流对拍） |
| 翻译与视图 | 自顶向下单遍翻译；导出 `tokens`、`events`、`symtab`、`xref`、`quad`、`backpatch`、`prov`、`parse_tree`、`ast`、`postfix`、`triples`、`indirect_triples` | 在共有视图逐字节不变的基础上，并行运行自底向上归约回填对拍并开放 `backpatch_bottom_up`、`reductions`、`bottom_up_equal`、`annotated_tree`、`attribute_graph` |
| 讲解、自测与核对 | `pl0 explain <CODE>`、`pl0 quiz`（8 基础题型）、`pl0 check`（基础 6 类 + 文法 3 类） | `pl0 explain <file> --at 行:列` 全链路溯源、`pl0 quiz`（追加 3 高级题型）、`pl0 check --bottom-up`（仅 PL/0） |
| 目标与优化（与档位无关） | 与档位无关（`basic` 与 `advanced` 均可用）：支持 `-O0`（默认）、`-O1`（`local`/`dce`）、`-O2`（5 趟迭代，实测 `--profile=basic -O2` 正常；优化器按函数粒度判断：仅含数组、指针、返回值等扩展四元式或带结果 `Call` 的函数整体跳过，不含扩展四元式的 C− 函数照常参与优化）以及 P-code / WebAssembly / LLVM IR 多目标后端 | 同左（不随 `--profile` 开关受限；另 C− 与手写扩展 `.ir` 在 `basic` 档位下使用扩展指令 `LDA`/`LDI`/`STI` 与返回槽） |

## 可复现命令

```sh
pl0 run examples/fact.pl0 --input=5
pl0 run tests/cases/cminus/gcd/prog.cm --input=48,18
pl0 grammar --railroad -o docs/report/figures/railroad
pl0 coverage $(find tests/cases -name "prog.pl0" | sort)
```
