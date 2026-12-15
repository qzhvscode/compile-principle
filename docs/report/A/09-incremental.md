# 增量词法/语句级语法分析（Q7）与 Flex/Bison 对照前端（Q2）

## 增量分析设计

`src/incremental` 提供 `IncrementalDocument(source)` 与 `apply(TextEdit)`，词法与语法两条线各自
复用能复用的部分，同时保证与全量 `Lexer + RecursiveDescentParser` 的 `tokens`、序列化
`events`、`syntax_diags` 三项逐项等价（严格性质测试，不靠抽样）。

### 增量词法

- 每行缓存单词（lexeme/value/行列/偏移/旧 token 下标）与词法诊断；编辑后从受影响首行起逐行
  重新扫描，把新行结果与旧缓存对应行按 `delta_bytes`、`delta_lines` 平移后逐项比较；
  一旦一致，本行及后续行直接复用旧缓存仅平移 `offset`/`line`（列相同）。前缀行原样复用。
- 单词逐行独立（PL/0 无跨行 token 与注释），因此按行重扫再按偏移/行号平移与全量词法一致；
  Ident 的 `NameId` 在拼接后统一按新顺序重新驻留，保证 `Token.value` 也一致。
- `Content-Length` 无关；`EditStats` 返回 `rescan_lines`、`rescan_tokens`、`reused_tokens`、
  `reparse_begin_offset`/`reparse_end_offset`、`reparsed_tokens` 与 `fallback`。

### 语句级语法增量

- 为 `RecursiveDescentParser` 新增只读入口 `parse_rule(NontermId, TokenStream&, EventSink&,
  DiagSink&)`，只接受 `Statement`/`Body`/`Block`，复用原 Analyzer 的对应规则，不改变 `parse()`。
- 从旧事件流重建 `Enter`/`Exit` 嵌套树，记录节点的 `event_begin/event_end` 与 `first/last`
  单词下标。改动单词区间由增量词法的旧→新 token 下标映射与 origin 直接得出。
- 选覆盖改动区间的最小 `Statement`/`Body`/`Block` 节点，要求首尾单词原样复用（边界不变）；
  改动触及首尾单词时自然退到父 `Body`/`Block`。越界、跨 `procedure` 首部、原文档已有错误、
  局部 `parse_rule` 报错或未恰好消费子树单词、事件锚点无法映射时，安全退回全量并累计 `fallback`。
- 局部重分析把子树后紧邻的下一个单词一起作为 lookahead 流提供（递归下降有一词超前，
  否则空规则 `Enter` 会锚到 EOF 而非真实后继词）；子树外旧 `Token` 事件按旧→新下标映射，
  `Enter`/`Exit`/`Action` 零宽锚点按子树首尾边界与后缀 token 边界映射后拼回，从而与全量事件
  逐字节一致。

### 性质测试实测（2500 轮）

`tests/unit/test_incremental.cpp` 用 `core/random.hpp` 的 `SplitMix64`，种子 `1..5` 各 500 轮
（共 2500 轮），从 `tests/cases/**/*.pl0` 合法源码中随机选输入，7 类编辑均覆盖：
插字符、删字符、替换单词、复制行、删整行/语句、追加合法语句（在最后 `end` 前插入
`;\n  zz := 1\n`）、插入中文/emoji 非法字节。每轮逐项断言 `tokens`（含 kind/lexeme/value/
line/col/offset）、序列化 `events`、`syntax_diags` 与全量 `Lexer+RD` 完全相同。

实测统计：

```
[incremental] rounds=2500 incremental_ok=410 fallback=2090 fallback_ratio=0.836
avg_rescan_token_ratio=0.858683 avg_rescan_lines=11.3608 avg_reparsed_tokens=51.454
```

说明：fallback 包括随机替换/插入/删除造成的多数语法或词法错误（按设计一旦出错统一退回全量，
保证不输出与全量不一致的事件），以及触及边界/过程首部的编辑；所有轮次三项等价断言 0 失败。

## Flex/Bison 对照前端（Q2）

- `tools/flexbison/pl0.l`：15 关键字、运算符（`:=` `<=` `>=` `<>` 等）、标识符/整数规则与
  C++ `src/lex/lexer.cpp` 对齐（含 `:` 的 E1002、非法字节跳过记 E1001、整数越界值 0 记 E1003；
  CRLF 按一个换行，字节列与偏移逐字节维护）。
- `tools/flexbison/pl0.y`：按 `grammar/pl0.grammar` 69 条产生式逐条转写（`/* rule n */`）；
  悬空 else 依靠 Bison 默认移进归最近 `then`，`%expect 1` 锁定唯一 S/R 冲突
  （证据见 `docs/report/A/evidence/bison-conflicts.txt`）。
- `tools/flexbison/main.c`：`--tokens` 输出与 C++ token 同构 JSON；`--parse` 输出
  `{"accept":...,"line":N}`（词法错误优先按首错行）。
- `tools/flexbison/CMakeLists.txt`：`find_package(FLEX/BISON REQUIRED)`，独立目标
  `pl0_flexbison`（不加 `PL0_WERROR`），注册 CTest `flexbison.compare`（`LABELS flexbison`）。
- `compare.py`：对 `tests/cases/**/*.pl0` + `pl0 fuzz gen --count=2000 --seed=1` 生成的程序断言
  词法流逐项一致、接受/拒绝判定与 RD 一致，输出首错行号一致率、吞吐量（MB/s）与代码行数对比。
- 根 `CMakeLists.txt` 默认 `PL0_FLEX_BISON=OFF`，Windows 零影响；`.github/workflows/ci.yml`
  仅追加独立 Ubuntu job `flexbison`（安装 flex bison → 构建 `pl0` 与 `pl0_flexbison` →
  `ctest -L flexbison`），既有 4 项矩阵 job 不变。
