# 增量分析（`src/incremental`）

- **负责人**：A
- **里程碑**：M5

## 公开 API（`incremental.hpp`）

```cpp
struct TextEdit { std::uint32_t begin_offset, end_offset; std::string text; };
struct EditStats {
  std::size_t rescan_lines, rescan_tokens, reused_tokens;
  std::uint32_t reparse_begin_offset, reparse_end_offset;
  std::size_t reparsed_tokens;
  bool fallback;
};
class IncrementalDocument {
 public:
  explicit IncrementalDocument(std::string source, Profile profile = Profile::Basic);
  EditStats apply(const TextEdit& edit);
  const std::vector<Token>& tokens() const;
  const std::vector<explain::RecordedEvent>& events() const;
  const std::vector<Diag>& syntax_diags() const;
  const std::string& text() const;
};
```

## 增量词法（`lexer_cache.cpp`）

- 缓存在行粒度：每行保存该行单词（lexeme、Value、行列/偏移与原 token 下标）和词法诊断。
- 编辑后从受影响首行开始逐行重新扫；把新行扫描结果与旧缓存对应行按
  `delta_bytes = new_size - old_size`、`delta_lines = new_line_count - old_line_count`
  平移后逐项比较——一旦一致，本行与后续行直接复用旧缓存并平移 `offset`/`line`（列不变），
  不再重扫。前缀整行原样复用；新扫单词重新按新顺序驻留标识符名，使 `Token.value` 也与全量一致。
- EOF token 按最后一行位置重新生成；词法诊断按行序拼接。
- `EditStats` 记录重扫行数、重扫单词数、复用单词数与编辑范围。

## 语句级语法增量（`reparse.cpp` + `parse::RecursiveDescentParser::parse_rule`）

- `parse_rule(NontermId rule, TokenStream&, EventSink&, DiagSink&)` 只接受
  `Statement`/`Body`/`Block`，直接复用递归下降的对应规则，不改变 `parse()` 行为。
- 从旧事件流重建 `Enter`/`Exit` 嵌套树，记录每个 `Statement`/`Body`/`Block` 的事件区间与
  首尾单词区间；在节点中找覆盖本次改动旧/新单词区间的最小节点，且首尾单词必须原样复用
  （首尾单词被改则向父节点退让，找 `Body`/`Block`）。
- 在截取的单词区间上调用 `parse_rule` 重算局部事件；区间外旧事件按旧→新单词下标映射与
  锚点边界映射（子树首/尾单词起点终点、后缀词边界）平移后拼回。局部重分析附带紧跟子树的
  下一个单词作为超前 lookahead，保证空规则 `Enter` 锚点与全量分析逐字节一致。
- 以下情况一律安全退回全量 `Lexer + RecursiveDescentParser` 并置 `fallback = true`：
  原文档已有词法/语法错误、本次重扫产生词法错误、改动覆盖/跨越 `procedure` 首部、
  找不到边界单词未变的最小节点、局部重分析有语法错误或未恰好消费子树单词、
  或事件锚点无法映射。

## 验收

`tests/unit/test_incremental.cpp` 用 `core/random.hpp` 的 `SplitMix64` 种子 `1..5` 各 500 轮
（共 2500 轮），随机选 `tests/cases/**/*.pl0` 合法源码，施加插删字符、替换单词、复制行、
删整行/语句、追加合法语句、插入中文/emoji 非法字节等编辑；每轮断言 `tokens()`（kind、lexeme、
value、line/col/offset）、序列化 `events()` 与 `syntax_diags()` 与全量 `Lexer+RD` 100% 逐项相等。
实测 2500 轮：`incremental_ok=410`、`fallback=2090`（`fallback_ratio=0.836`）、
平均重扫单词占比 `0.858683`、平均重扫行数 `11.36`、平均重解析单词数 `51.45`（详见报告
`docs/report/A/09-incremental.md`）。
