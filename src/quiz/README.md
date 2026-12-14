# 答辩自测（`src/quiz`）

`src/quiz` 基于前端与中端真实编译产物（`pipeline::CompileResult`）自动生成答辩自测题与判题结果，不依赖后端和虚拟机。

## 模块结构

- `random.hpp`：跨平台确定性随机与哈希原语（`SplitMix64`、无偏拒绝采样 `next_bounded`、Fisher–Yates 洗牌与 64 位 FNV-1a 哈希），不依赖标准库实现相关的分布或洗牌算法，保证 Linux GCC/Clang 与 Windows MSVC/MinGW 产出逐字节一致。
- `quiz.hpp` / `quiz.cpp`：11 种题型的候选生成、去重、确定性抽样与五种题型判题器。
- `quiz_json.cpp`：`quiz_json`、`grade_json` 与经典 locale 的 `quiz_text` 导出。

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
