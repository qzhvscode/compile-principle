# 前端管线

`compile_source` 接收源码和实现 `ParserEngine` 的解析引擎，返回未优化的中间表示、诊断及讲解数据。引擎从 `TokenStream` 获取带溯源编号的单词，按[契约 §4](../../docs/contracts.md#4-事件流与语义动作)发出事件。词法和语法错误经同一个诊断接收器进入转译器。事件校验及自底向上路径的违规结果保存在 `violations`，与语言诊断分别报告。

`dump_json` 按请求顺序输出 `events`、`symtab`、`xref`、`quad`、`backpatch`、`prov`、`postfix`、`triples` 和 `indirect_triples`。调用方请求事件前需设置 `record_events`。Token 事件的下标按词法扫描顺序计算，包含恢复中跳过的词。A 侧后续提供 `tokens` 视图。共有视图在两档中一致。`advanced` 另行消费相同的事件，提供 `backpatch_bottom_up` 和 `reductions`。`bottom_up_equal` 表示两条翻译路径均完成且逐条相同。主翻译失败时自底向上视图为空。

四份 M0 `expected-dump.json` 由测试引擎读入手算事件基准，结合真实扫描和转译生成，供工作台对照。

基准内的 `prov` 只作为同一次编译内部的关联键。工作台应按此关联，具体编号随登记顺序变化，届时需要统一重新生成静态基准。

录制事件时，两个档位均可请求 `parse_tree` 与 `ast`。`CompileResult::tokens` 保存扫描序列以关联叶子，`tokens` 视图仍由 A 提供。AST 的名字绑定由符号声明区间和成功引用的区间提供。

`advanced` 且录制事件时还可请求 `annotated_tree` 与 `attribute_graph`。属性实例号按归约计算顺序分配，回填边携带 `backpatch_bottom_up` 的操作序号。语法树和属性图有独立 DOT 导出，可用于报告作图。

## 按位置讲解

`pipeline::explain_at(result, line, col, downstream)` 需要 `advanced` 和 `record_events`。编号百科 `explain::explain_code` 与 `explain::explain_code_text` 在两个档位均可独立调用。

1. 以同一文件、1 起行列和左闭右开区间匹配真实词法单词。空白或注释选同一行左侧最近单词，报告“按左侧最近单词解释”。EOF 不作为候选。超出 EOF 或无左侧单词时仅返回位置覆盖的诊断。
2. 语法路径从事件栈截取，Error 或缺少 AST 时仍可返回。AST 可用时从根到叶收集覆盖查询点的节点。回退命中时使用单词起点。
3. 标识符优先匹配声明区间，再匹配成功引用区间。用途错误已经绑定名字时按声明作用域补充符号信息，成功引用字段为空。
4. 一次构建溯源反向索引，收集 token 所有可达的四元式为 direct，加入最内层 AST 语句覆盖锚点的 statement 记录。尾部零宽动作仍归所属语句。两类重合时保留 direct，按过程编号与四元式下标排序。账本同过程的 sites 或 inputs 含该下标时记录其序号，排序去重。
5. 外部 P-code/Run 记录通过 `quad_prov` 关联。注册表中可达的同阶段记录也会纳入，缺少指令或步号元数据时使用登记号。按阶段和下标排序去重，外部记录优先。
6. 返回覆盖查询点或与命中词法区间相交的全部诊断，零宽诊断可在锚点命中。文本附百科规则、示例和修改建议，JSON 见 [讲解视图](../../docs/schema.md#explain)。

D 的 driver 可先把 P-code 指令下标、反汇编文本、四元式 prov、源码行及可用的 VM 步传入 API。后续 D 在注册表中登记 PCode/Run 后，查询可沿同一反向索引下钻。
