# 前端管线

`compile_source` 接收源码和实现 `ParserEngine` 的解析引擎，返回未优化的中间表示、诊断及讲解数据。引擎从 `TokenStream` 获取带溯源编号的单词，按[契约 §4](../../docs/contracts.md#4-事件流与语义动作)发出事件。词法和语法错误经同一个诊断接收器进入转译器。可选事件校验结果保存在 `violations`，与语言诊断分别报告。

`dump_json` 按请求顺序输出 `events`、`symtab`、`xref`、`quad`、`backpatch` 和 `prov`。调用方请求事件前需设置 `record_events`。Token 事件的下标按词法扫描顺序计算，包含恢复中跳过的词。A 侧后续提供 `tokens` 视图。档位当前只影响外层 `profile` 字段。

四份 M0 `expected-dump.json` 由测试引擎读入手算事件基准，结合真实扫描和转译生成，供工作台对照。

基准内的 `prov` 只作为同一次编译内部的关联键。工作台应按此关联，具体编号随登记顺序变化，届时需要统一重新生成静态基准。
