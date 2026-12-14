# 全链路溯源

- **负责人** B（钱梓恒）
- **依据** 实现方案 §3.3、[公共契约 §7](../../docs/contracts.md#7-溯源) 与 [JSON 契约](../../docs/schema.md#prov)

`ProvRegistry` 保存一次编译的溯源记录。用 `add(stage, range, parents)` 登记产物。父节点必须已存在，重复父节点按首次出现顺序去重。编号从 1 连续分配，校验失败不占号。

- `contains`、`at`、`records` 和 `size` 用于查询。入表后，之前取得的引用和视图可能失效。
- `ancestors(id)` 返回编号升序的全部祖先，`source_of(id)` 优先取自身区间，再按广度和直接父节点顺序回溯最近的区间。
- `source_map()` 导出所有直接带区间的记录。它与翻译器用于后端行号定位的 `sources()` 视图使用同一种映射类型。翻译器的映射只收录自己发射的四元式和实际回填的动作锚点。
- `prov_json(registry)` 按编号输出可嵌入版本化 JSON 的数组。

翻译器可以自建注册表，也可以与上游共享一张表并复用已登记的单词编号。注册表只依赖公共源码位置及溯源类型。命令行解释和 C/D 后续阶段的登记在各自模块接入。

## 规范事件基准与校验

`event_tools.hpp`（`namespace pl0::explain`）中的 `EventRecorder` 按经典 locale 录制 UTF-8 文本，每个事件占一行，以 LF 结束，可选向下游原样转发。`TeeEventSink` 可以将同一事件送到校验器和连接翻译器的录制器。

| 事件 | 文本格式 |
|---|---|
| Enter / Exit | `ENTER Prog` / `EXIT Prog`，保留空产生式 |
| Token | `TOKEN IDENT demo 1:9-1:13`。标识符输出原名，整数输出十进制属性，其他词类在属性位置写 `-`。EOF 用零宽区间 |
| Action | `ACTION ProgramBegin 1:13`，动作名使用枚举拼写 |
| Error | `ERROR <code_num> 1:9-1:13`（如 `ERROR 2009 1:9-1:13`，无编号时写 `-`），输出错误码编号与诊断区间 |

`EventValidator(source)` 用严格模式 Lexer 独立扫描真实源码，再比对事件中单词的种别、原文、整数值与完整 SourceRange。标识符按原名比较，允许不同名字表中的编号不同。事件结构按严格文法直接右部检查，26 个动作须位于规定宿主和位置。校验器检查 Enter 的词首、Exit 的末词或空规则锚点、Action 的上一词终点。空规则可能先到超前词，再回到上一词终点发动作，因此按事件角色检查锚点，Token 区间须单调且不重叠。

`finish()` 返回零起事件序号、源码区间和中文原因。提供源码时默认严格核对完整词流。可用 `allow_skipped_tokens_after_error` 允许恢复标记之后跳过部分词，已发出的词仍逐项核对。恢复允许受影响产生式缺项，保留其余事件的顺序。校验依据已经发出的 Enter、Token 和 Action 匹配右部候选，解析引擎仍负责选择产生式。

四份 `tests/cases/m0/*/expected-events.txt` 用真实源码词流、录制文本和翻译四元式三重核验。文本比较兼容 CRLF 检出，位置比较使用读取到的源码原始字节。本目录仅依赖公共头文件与词法器，不反向依赖 `src/ir/`、`src/backend/`、`src/vm/`。
