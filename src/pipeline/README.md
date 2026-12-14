# 前端管线

`compile_source` 接收源码和实现 `ParserEngine` 的解析引擎，返回未优化的中间表示、诊断及讲解数据。引擎从 `TokenStream` 获取带溯源编号的单词，按[契约 §4](../../docs/contracts.md#4-事件流与语义动作)发出事件。词法和语法错误经同一个诊断接收器进入转译器。事件校验及自底向上路径的违规结果保存在 `violations`，与语言诊断分别报告。

`dump_json` 按请求顺序输出 `events`、`symtab`、`xref`、`quad`、`backpatch`、`prov`、`postfix`、`triples` 和 `indirect_triples`。调用方请求事件前需设置 `record_events`。Token 事件的下标按词法扫描顺序计算，包含恢复中跳过的词。A 侧后续提供 `tokens` 视图。共有视图在两档中一致。`advanced` 另行消费相同的事件，提供 `backpatch_bottom_up` 和 `reductions`。`bottom_up_equal` 表示两条翻译路径均完成且逐条相同。主翻译失败时自底向上视图为空。

四份 M0 `expected-dump.json` 由测试引擎读入手算事件基准，结合真实扫描和转译生成，供工作台对照。

基准内的 `prov` 只作为同一次编译内部的关联键。工作台应按此关联，具体编号随登记顺序变化，届时需要统一重新生成静态基准。

录制事件时，两个档位均可请求 `parse_tree` 与 `ast`。`CompileResult::tokens` 保存扫描序列以关联叶子，`tokens` 视图仍由 A 提供。AST 的名字绑定由符号声明区间和成功引用的区间提供。

`advanced` 且录制事件时还可请求 `annotated_tree` 与 `attribute_graph`。属性实例号按归约计算顺序分配，回填边携带 `backpatch_bottom_up` 的操作序号。语法树和属性图有独立 DOT 导出，可用于报告作图。
