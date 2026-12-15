# 增量词法/语句级语法分析（Q7）与 Flex/Bison 对照前端（Q2）

## 增量分析设计

`src/incremental` 提供 `IncrementalDocument(source)` 与 `apply(TextEdit)`，词法与语法两条线各自
复用能复用的部分，同时保证与全量 `Lexer + RecursiveDescentParser` 的 `tokens`、序列化
`events`、`syntax_diags` 三项逐项等价。正确性由 2500 轮随机编辑的性质测试（5 组种子 × 500 轮）
验证：每轮对比单词流、序列化事件流与语法诊断，未发现不一致；每轮性质测试为单次编辑，连续
多步编辑可作为后续补充用例。

### 增量词法

- 每行缓存单词（lexeme/value/行列/偏移/旧 token 下标）与词法诊断；编辑后从受影响首行起逐行
  重新扫描，把新行结果与旧缓存对应行按 `delta_bytes`、`delta_lines` 平移后逐项比较；
  一旦一致，本行及后续行直接复用旧缓存仅平移 `offset`/`line`（列相同）。前缀行原样复用。
- 单词逐行独立（PL/0 无跨行 token 与注释），因此按行重扫再按偏移/行号平移与全量词法一致；
  Ident 的 `NameId` 在拼接后统一按新顺序重新驻留，保证 `Token.value` 也一致。
- `EditStats` 返回 `rescan_lines`、`rescan_tokens`、`reused_tokens`、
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
每轮为单次编辑（在原始合法源码上施加一次编辑后与全量结果对比）；连续多步编辑（在编辑结果上
继续编辑）尚未纳入本轮随机测试，可作为后续补充用例。

实测统计（全部 2500 轮；口径：重扫比例 = `rescan_tokens / (rescan_tokens + reused_tokens)`，
包含安全回退轮次）：

```
[incremental] rounds=2500 incremental_ok=410 fallback=2090 fallback_ratio=0.836
avg_rescan_token_ratio=0.858683 avg_rescan_lines=11.3608 avg_reparsed_tokens=51.454
```

**重扫比例分拆说明**：总重扫比例 `0.858683`（约 `0.859`）**包含了 2090/2500（83.6%）次安全
回退到全量分析的轮次**；这些轮次每次都重扫全文（重扫比例 1.0），显著抬高了总比例。为在
不改动仓库源码的前提下得到分拆数据，在仓库外临时编译一次性测量程序，链接当前构建好的增量
模块，使用同一 5 个种子 × 500 轮编辑统计如下：

| 统计范围 | 轮次 | 合计口径重扫比例 | 逐轮平均重扫比例 | 合计口径重分析单词占比 | 逐轮平均重分析占比 | 平均重扫行数 | 平均重分析单词数 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 全部轮次 | 2500 | 119855 / 139580 = 0.858683 | 0.878995 | 128635 / 139580 = 0.921586 | 0.933160 | 11.360800 | 51.454000 |
| 局部成功 | 410 | 6149 / 25874 = 0.237652 | 0.262164 | 14929 / 25874 = 0.576988 | 0.592437 | 2.365854 | 36.412195 |
| 安全回退 | 2090 | 113706 / 113706 = 1.000000 | 1.000000 | 113706 / 113706 = 1.000000 | 1.000000 | 13.125359 | 54.404785 |

统计口径：`重扫比例 = rescan_tokens / (rescan_tokens + reused_tokens)`；
`重分析单词占比 = reparsed_tokens / (rescan_tokens + reused_tokens)`，分母为该轮非 EOF 单词数
（`reused_tokens` 不含 EOF）。`合计口径` 按各轮 token 数加权（总分子 / 总分母）；`逐轮平均`
为各轮比值的算术平均。局部成功轮次的平均总单词数为 `63.107317`，回退轮次为 `54.404785`。
可见仅 410 轮局部成功时，合计口径重扫比例降至 `0.237652`（约 `0.238`）、逐轮平均为
`0.262164`（约 `0.262`），重分析单词占比分别为 `0.576988`（约 `0.577`）与 `0.592437`
（约 `0.592`），平均重扫 2.37 行、平均重分析 36.41 个单词；而回退的 2090 轮全部按全文
重扫与重分析计入，使全部 2500 轮的总重扫比例上升到 `0.858683`。

说明：fallback 包括随机替换/插入/删除造成的多数语法或词法错误（按设计一旦出错统一退回全量，
保证不输出与全量不一致的事件），以及触及边界/过程首部的编辑；所有轮次三项等价断言 0 失败。

### 性能实测与现状说明

需要明确：**当前实现减少了局部分析时的重扫行数与重分析单词数，但在总耗时上并未低于全量
分析**；因此报告与答辩中不主张当前版本已经提升了绝对运行速度。

`-O2` 实测对照（独立审查实测；口径：大程序反复修改单个整数，各测 3 次）：

| 程序规模（单词数） | 全量分析 | 局部增量成功 | 含语法错误或从错误恢复 |
| ---: | ---: | ---: | ---: |
| 703 | 1.8–1.9 ms | 1.8 ms | 2.8–3.2 ms |
| 6823 | 14–17 ms | 13–17 ms | 20–26 ms |
| 68023 | 144–169 ms | 263–270 ms | 209–283 ms |

从代码结构看，可能的原因（未做性能剖析）：

- 每次编辑仍整篇重新切分全部行、复制全部单词、重新驻留标识符、构建覆盖全文的 `std::map`
  （旧→新 token 下标映射）并重建全部事件；局部省下的重扫行数和重分析单词数被这些全量开销
  抵消，文档越大反而越明显。
- 发生回退时会丢弃已经完成的增量词法结果再重扫一遍全文，错误路径比全量分析更慢。
- 例如插入单个空行在当前实现中也会触发回退，导致常见的无害编辑落入最慢路径。

后续优化方向：回退时复用已完成的增量词法结果（避免二次全量词法扫描）；用紧凑的下标数组
替换覆盖全文的 `std::map`，减少每次编辑的分配与查找开销。

## Flex/Bison 对照前端（Q2）

- `tools/flexbison/pl0.l`：15 关键字、运算符（`:=` `<=` `>=` `<>` 等）、标识符/整数规则与
  C++ `src/lex/lexer.cpp` 对齐（含 `:` 的 E1002、非法字节跳过记 E1001、整数越界值 0 记 E1003；
  CRLF 按一个换行，字节列与偏移逐字节维护）。
- `tools/flexbison/pl0.y`：按 `grammar/pl0.grammar` 69 条产生式逐条转写（`/* rule n */`）；
  悬空 else 依靠 Bison 默认移进归最近 `then`，`%expect 1` 锁定唯一 S/R 冲突
  （Bison 3.8.2 的真实终端输出与 `%expect 0` 复核见
  `docs/report/A/evidence/bison-conflicts.txt`）。
- `tools/flexbison/main.c`：`--tokens` 输出与 C++ token 同构 JSON；`--parse` 输出
  `{"accept":...,"line":N}`（词法错误优先按首错行）。
- `tools/flexbison/CMakeLists.txt`：`find_package(FLEX/BISON REQUIRED)`，独立目标
  `pl0_flexbison`（不加 `PL0_WERROR`），注册 CTest `flexbison.compare`（`LABELS flexbison`）。
- `compare.py`：PR #44 时语料对 `tests/cases/**/*.pl0`（PR #44 时 143 个用例；当前主干用例
  增至 198 个，对应 2198 个程序）+ `pl0 fuzz gen --count=2000 --seed=1` 生成的 2000 个随机
  程序，共 2143 个程序逐项对比：词法流一致 2143/2143、接受/拒绝判定与 RD 一致 2143/2143、
  31 个被拒程序首错行号一致 31/31 = 100.00%。脚本还输出吞吐量（MB/s）与
  代码行数对比；其中吞吐量统计包含子进程启动与 JSON 序列化开销，且两端工作量不同
  （C++ 端经 `pl0 dump` 输出 RD 结果，Flex/Bison 端另起 `--tokens` 与 `--parse` 两次进程），
  **不作为纯解析速度对比依据**。对照代码行数时，手写前端还包含错误恢复与完整事件流输出，
  行数差异也不等同于解析核心复杂度的差异。
- 根 `CMakeLists.txt` 默认 `PL0_FLEX_BISON=OFF`，Windows 零影响；`.github/workflows/ci.yml`
  仅追加独立 Ubuntu job `flexbison`（安装 flex bison → 构建 `pl0` 与 `pl0_flexbison` →
  `ctest -L flexbison`），既有 4 项矩阵 job 不变。
