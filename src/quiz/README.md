# 答辩自测（`src/quiz`）

`src/quiz` 基于前端与中端真实编译产物（`pipeline::CompileResult`）自动生成答辩自测题与判题结果，不依赖后端和虚拟机。

## 模块结构

- `random.hpp`：跨平台确定性随机与哈希原语（`SplitMix64`、无偏拒绝采样 `next_bounded`、Fisher–Yates 洗牌与 64 位 FNV-1a 哈希），不依赖标准库实现相关的分布或洗牌算法，保证 Linux GCC/Clang 与 Windows MSVC/MinGW 产出逐字节一致。
- `quiz.hpp` / `quiz.cpp`：11 种题型的候选生成、去重、确定性抽样与五种题型判题器。
- `quiz_json.cpp`：`quiz_json`、`grade_json` 与经典 locale 的 `quiz_text` 导出。
- `handcheck.hpp` / `handcheck.cpp`：手算核对引擎、宽容匹配规则、插件注册表（`CheckerRegistry`）及 `handcheck_json` / `handcheck_text` 导出；构造函数末尾显式调用 `register_grammar_checkers(*this)`（`pl0core` 是静态库，禁止依赖全局静态对象自注册）。
- `checkers/grammar_checkers.hpp` / `grammar_checkers.cpp`：文法核对插件 `first_follow`、`select`、`ll1_table`，规范答案渲染函数 `render_first_follow` / `render_select` / `render_ll1_table`，以及内嵌课程文法来源 `grammar::strict_grammar()`（定义在 `src/grammar/syntax_error.hpp`，任意目录可用）。本目录只 include `../../grammar/grammar.hpp`、`../../grammar/ll1.hpp` 与 `../../grammar/syntax_error.hpp`，`src/grammar/` 不反向依赖 `quiz`。

## 题型与档位

| 题型 | 形式 | 档位 | 证据视图 |
|---|---|---|---|
| `level_diff` | `integer` | `basic` | `xref` |
| `frame_layout` | `integer` | `basic` | `symtab` |
| `backpatch_target` | `integer` | `basic` | `backpatch` |
| `backpatch_order` | `sequence` | `basic` | `backpatch` |
| `postfix` | `text` | `basic` | `postfix` |
| `triples` | `single` | `basic` | `triples` |
| `indirect_order` | `sequence` | `basic` | `indirect_triples` |
| `semantic_rule` | `single` | `basic` | `diagnostics` |
| `attribute_value` | `text` | `advanced`（需 `record_events`） | `attribute_graph` |
| `attribute_dependency` | `multiple` | `advanced`（需 `record_events`） | `attribute_graph` |
| `explain_chain` | `multiple` | `advanced`（需 `record_events`） | `explain` |

## 约束与判题规则

- 题面一律使用源码中的真实标识符名，不暴露内部编号 `sN`。
- 题目 `id` 由题型与编译证据主键经 FNV-1a 64 位哈希生成，严格与 `seed` 无关，便于工作台跨轮记录错题。
- `quiz_json(quiz, false)` 省略 `keys`，不向题面输出答案或解析。
- 判题规则：`integer` 按有符号整数比较；`single` 忽略首尾空白与 ASCII 大小写；`multiple` 去重后按集合比较；`sequence` 逐项比较并在不匹配时记录 0 起 `first_mismatch`；`text` 合并连续空白、忽略大小写，并接受源码标识符名与对应 `sN` 等价写法。
- 在 `basic` 档位显式请求高级题型，或在未开启 `record_events` 时显式请求属性/讲解题型，抛出 `std::invalid_argument`。

## 手算核对（`handcheck`）

学生按约定文本格式提交手算结果后，`handcheck(what, answer, result, options)` 逐项比对编译产物，返回精确的 `ok` / `mismatch` / `missing` / `extra` 判定、首处错误 `first_error`、中文解析与结构化 `Evidence`。

### 内置核对项与档位

| 核对项 | 档位 | 输入格式约定 |
|---|---|---|
| `quad` | `basic` | 沿用 `expected-quads.md`（`下标 \| (Op, a1, a2, res)`，兼容带/不带表头、`## 过程名` 分节与方案 §7.3 的“回填后”列） |
| `backpatch` | `basic`（自顶向下）/ `advanced`（自底向上） | 每行一条：`[过程] makelist [i]` / `merge [..] [..] = [..]` / `backpatch [..] -> t`，与 `expected-backpatch-bottom-up.txt` 一致；`basic` 下启用 `bottom_up` 抛 `std::invalid_argument` |
| `symtab` | `basic` | `名称 \| 种类 \| 层 \| 偏移 \| 帧大小` |
| `xref` | `basic` | `名称 \| 行:列 \| read/write/call \| 层差` |
| `frame` | `basic` | `过程 \| 偏移 \| 槽位`（0=`SL`、1=`DL`、2=`RA`，3 起依次为形参与局部变量，对齐 `docs/contracts.md §8`） |
| `forms` | `basic` | 沿用 `expected-forms.md`（逆波兰式、三元式、间接三元式） |
| `first_follow` | `basic` | `FIRST(X) = {a, b, ε}` / `FOLLOW(X) = {a, $}`，支持 `%only FIRST`、`%only FOLLOW`、`%only Block, Exp` |
| `select` | `basic` | `SELECT(#12) = {...}` 或 `SELECT(A -> α) = {...}`，支持 `%only #3, #12` |
| `ll1_table` | `basic` | `M[X, a] = #k` / `M[X, a] = X -> α`，冲突格 `M[ElseOpt, else] = #k \| #m`，支持 `%rows` 与 `%conflicts 1` |

### 宽容规则与不宽容红线

- **编号基数换算**：支持通过 `HandcheckOptions::base`（CLI `--base`）显式指定或根据首条编号自动识别 `100` / `99+` 起始编号，跳转目标与回填下标按同一基数同步换算；方案 §7.3 原文阶乘手算表（100 起编号、省去下标 0 `Enter` 行、`t1`/`t2` 命名）可直接原样通过。
- **临时量严格双射改名**：允许 `t1`/`t2` 对应程序生成的 `t0`/`t1`，但强制双向唯一映射——两个不同程序临时量绝不能映射到同一学生临时量，同一程序临时量也不能映射到两个不同学生临时量。
- **运算符别名表**：按上下文等价识别 `j<`/`JLt`/`<`、`j<=`/`JLe`/`<=`、`j>`/`JGt`/`>`、`j>=`/`JGe`/`>=`、`j=`/`JEq`/`=`/`==`、`j<>`/`JNe`/`<>`/`!=`、`j`/`Jmp`、`jz`/`jf`/`Jz`、`:=`/`Assign`、`+`/`Add`、`-`/`Sub`（一元负号对应 `Neg`）、`*`/`Mul`、`/`/`Div`、`%`/`Mod`。
- **标识符等价**：同时接受源码真实名称（含可见常量名）与对应符号编号 `sN`。
- **严格校验项**：四元式条数、顺序、操作数语义与换算后的跳转目标、回填顺序、偏移、层差、帧大小均不放宽。

### 插件扩展点（`CheckerRegistry`）

`CheckerRegistry` 统一管理 9 个内置核对器（`quad`、`backpatch`、`symtab`、`xref`、`frame`、`forms`、`first_follow`、`select`、`ll1_table`），支持 `register_checker`、`find_checker`、`list_checkers` 与 `check`。文法核对器在注册表构造函数末尾通过 `register_grammar_checkers(*this)` 显式注册，不依赖静态初始化。

### 文法核对格式与产生式编号约定

三项文法核对均归 `basic` 档位，按行解析并去掉行尾 `\r`（兼容 CRLF）；忽略空行和以 `#`、`//` 开头的注释行；同一集合内重复元素去重不判错，只在 `explanation` 中提示“重复写了 x”。`item` 形如 `FIRST(Block)`、`FOLLOW(Block)`、`SELECT(#12)`、`M[ElseOpt, else]`、`冲突数`；`expected` 为按种别码升序、`ε` 放最后的规范写法（如 `{const, var, procedure, begin}`）。`evidence` 的视图固定为 `"grammar"`，键分别为 `first:X`、`follow:X`、`select:#k`、`ll1:X,a`、`ll1:conflicts`。

- **终结符写法**：可带或不带单引号；关键字与运算符按原文（`program`、`:=`、`<=` 等）；`IDENT` 接受 `id`/`ident`/`identifier`，`INTEGER` 接受 `num`/`number`/`integer`（均大小写不敏感）；`EOF` 接受 `EOF`/`$`/`#`；`ε` 接受 `ε`/`eps`/`epsilon`/`@` 与空串 `''`。非终结符名区分大小写，必须与内嵌严格文法 `grammar::strict_grammar()` 一致。规范渲染中终结符逗号写作 `','`，以免与集合分隔符混淆。
- **`first_follow`**：`FIRST(X) = {a, b, ε}` 或 `FOLLOW(X) = {a, $}`，花括号可省、逗号或空白分隔，也接受 `FIRST X: a b` 简写。规范答案为 35 个非终结符各一条 `FIRST` 与一条 `FOLLOW`（共 70 项）：`FIRST(X) = first(X)`，`nullable(X)` 时加 `ε`；`FOLLOW(X) = follow(X)` 且含 `EOF`，写 `ε` 判 `mismatch` 并说明“FOLLOW 集不含 ε”。`%only FIRST`、`%only FOLLOW` 或 `%only Block, Exp` 限定核对范围，未列出的项不算 `missing`，也不核对额外作答。
- **`select`**：`SELECT(#12) = {...}` 或 `SELECT(VarTail -> ',' VarItem VarTail) = {...}`。**产生式编号从 1 起**，即 `grammar.productions()` 下标 + 1（`#1` 是 `Prog` 的唯一产生式，共 69 条；`pl0 grammar --select` 按 `productions()` 顺序逐条输出，`LL1Table::entry()` 返回的 0 起下标在作答与展示时统一加 1）。按右部匹配时忽略 `@动作`，规范化 `ε` 与空白后须唯一匹配，0 条或多条判 `extra`。`SELECT` 不含 `ε`（写了判 `mismatch`）；右部可空而漏并 `FOLLOW(左部)` 时解释“右部可空，应并入 FOLLOW(左部)”。`%only #3, #12` 限定编号。
- **`ll1_table`**：`M[X, a] = #k` 或 `M[X, a] = X -> α`，冲突格写 `M[ElseOpt, else] = #k | #m`（顺序不限，允许尾随 `（冲突）` 或 `conflict` 注释）。规范答案为全部非空格子（`LL1Table::entry() >= 0`）并把 `conflicts()` 的第二候选补进同一格；本文法仅 `M[ElseOpt, else]` 一处悬空 else 移进-归约冲突，只写一条判 `mismatch` 并解释“悬空 else 冲突：两条候选都在这一格，教材按‘else 与最近的 then 配对’优先选带 else 的候选”。填写空格子判 `extra`，漏写非空格子判 `missing`。`%rows Statement, ElseOpt` 仅核对指定行；末尾附加 `item = "冲突数"`（期望 `"1"`），学生用 `%conflicts 1` 作答，未写判 `missing`。

### 内嵌严格文法

核对插件不读取磁盘文件或环境变量：`first_follow` / `select` / `ll1_table` 直接使用 `grammar::strict_grammar()`（定义于 `src/grammar/syntax_error.hpp`，返回带缓存的常量 `Grammar&`）。核心核对函数仍接收 `const grammar::Grammar&`，与文法来源解耦；因此无论当前工作目录在哪里、是否在仓库内，`handcheck(...)` 与 `pl0 check` 都可直接运行。
