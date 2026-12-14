# 答辩自测（`src/quiz`）

`src/quiz` 基于前端与中端真实编译产物（`pipeline::CompileResult`）自动生成答辩自测题与判题结果，不依赖后端和虚拟机。

## 模块结构

- `random.hpp`：跨平台确定性随机与哈希原语（`SplitMix64`、无偏拒绝采样 `next_bounded`、Fisher–Yates 洗牌与 64 位 FNV-1a 哈希），不依赖标准库实现相关的分布或洗牌算法，保证 Linux GCC/Clang 与 Windows MSVC/MinGW 产出逐字节一致。
- `quiz.hpp` / `quiz.cpp`：11 种题型的候选生成、去重、确定性抽样与五种题型判题器。
- `quiz_json.cpp`：`quiz_json`、`grade_json` 与经典 locale 的 `quiz_text` 导出。
- `handcheck.hpp` / `handcheck.cpp`：手算核对引擎、宽容匹配规则、插件注册表（`CheckerRegistry`）及 `handcheck_json` / `handcheck_text` 导出。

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

### 宽容规则与不宽容红线

- **编号基数换算**：支持通过 `HandcheckOptions::base`（CLI `--base`）显式指定或根据首条编号自动识别 `100` / `99+` 起始编号，跳转目标与回填下标按同一基数同步换算；方案 §7.3 原文阶乘手算表（100 起编号、省去下标 0 `Enter` 行、`t1`/`t2` 命名）可直接原样通过。
- **临时量严格双射改名**：允许 `t1`/`t2` 对应程序生成的 `t0`/`t1`，但强制双向唯一映射——两个不同程序临时量绝不能映射到同一学生临时量，同一程序临时量也不能映射到两个不同学生临时量。
- **运算符别名表**：按上下文等价识别 `j<`/`JLt`/`<`、`j<=`/`JLe`/`<=`、`j>`/`JGt`/`>`、`j>=`/`JGe`/`>=`、`j=`/`JEq`/`=`/`==`、`j<>`/`JNe`/`<>`/`!=`、`j`/`Jmp`、`jz`/`jf`/`Jz`、`:=`/`Assign`、`+`/`Add`、`-`/`Sub`（一元负号对应 `Neg`）、`*`/`Mul`、`/`/`Div`、`%`/`Mod`。
- **标识符等价**：同时接受源码真实名称（含可见常量名）与对应符号编号 `sN`。
- **严格校验项**：四元式条数、顺序、操作数语义与换算后的跳转目标、回填顺序、偏移、层差、帧大小均不放宽。

### 插件扩展点（`CheckerRegistry`）

`CheckerRegistry` 统一管理 6 个内置核对器，支持 `register_checker`、`find_checker`、`list_checkers` 与 `check`。保留 `"first_follow"` 扩展名称供 A 侧文法工具注册；未注册时调用 `check("first_follow", ...)` 将抛出明确提示的 `std::invalid_argument`。
