# 中间代码与回填

- **负责人** B（钱梓恒）
- **首次交付** M1
- **依据** 实现方案 §7.1–§7.3、课件第 7 章拉链回填、公共契约 §5–§6 与 §10

## 构建接口

`pl0::ir::QuadBuilder` 在 `quad_builder.hpp` 中提供以下操作。

| API | 作用 |
|---|---|
| `begin_function(proc, level)`、`end_function()` | 声明过程时开独立的代码与临时量计数，完成后归档。内层过程结束后恢复到外层；外层在 BlockReady 发射 Enter，函数以 Ret 结束 |
| `nextquad()`、`newtemp()`、`emit(..., prov)` | 读取下一条下标、分配函数内的 t0 起临时量、发射四元式并返回下标 |
| `makelist(site)` | 将本函数的一处未填跳转记入链 |
| `merge(a, b)` | 检查两条链均属于当前函数且尚未回填，按首次出现顺序去重 |
| `backpatch(list, target)` | 校验整条链，再把 None 改为 QuadIndex 并记录前后值。允许填到下一条尚未发射的指令，归档前必须发射该目标 |
| `finish_module(symbols)` | 检查函数栈、符号归档及过程/Call 完整性，返回主程序在首位、其余函数按过程 SymId 升序的 Module |

`PatchList` 只能由同一活跃函数使用。默认空链可用于任意函数，方便构造可选分支。越界、跨函数、已填跳转和非跳转位置会抛出带中文说明的 `std::logic_error`。修正失败原因后可重新调用，失败的回填不改动代码或账本。跳转目标使用 QuadIndex，Label 保留为独立标记。

## 账本与导出

`ledger()` 按调用顺序暴露只读记录。每项含 `seq`、`op`、`proc`、`prov`、`inputs`、`sites`、`target`、`changes`。三种原语都可传入溯源编号，默认 0。函数开启、直接发射已知目标的跳转等操作无需进账。

`ir_json.hpp` 提供 `quad_json(module)` 和 `backpatch_json(ledger)`。两者返回与 [JSON 契约](../../docs/schema.md) 对应的数组值，后续命令行可按需写入带版本号的对象。函数级 prov 当前为 0，每条四元式保留 emit 传入的编号。

`tests/unit/test_ir_core.cpp` 直接构建和逐条核对手写四元式及回填序列。

## 规范事件翻译

`Translator(names, sink)` 消费 [公共事件契约](../../docs/contracts.md#4-事件流与语义动作) 中的 26 个动作。词法器和语法分析器使用 `translator.diagnostics()` 报告诊断，语法分析器把规范事件交给 `on_event`。Token 事件的标识符属性来自同一张名字表。翻译器复制属性与区间，保留产生式自己的标识符、运算符和实参，在表达式尾部按动作顺序归并操作数。运算生成新临时量，常量符号读取直接取值。

`finish()` 返回可执行标记与可选的未优化 `Module`。`symbols()` 和 `ledger()` 可查询说明—引用和回填账本，`sources()` 提供 `ProvId → SourceRange`。每条四元式使用独立的非零溯源号，区间取动作锚点。makelist 共享其跳转四元式的溯源号，实际回填另记当时的锚点。嵌套 if/while 分别保存自己的真、假链，已知循环回边直接发射。

首次 Error、Fatal 或 Error 事件使本次翻译进入仅语义检查模式。后续声明与可检查的引用继续处理，IR 构建器停止接收调用。中毒状态下遇到异常运算符（如恢复期 `RelOp`/`MulOp` 出现非法词）仍保留 S07 检查并压入未知值，遇到不匹配的 `Exit` 时向下匹配最近规则并依次关闭作用域（全栈无匹配则忽略），全程不抛异常。退出受损产生式时以该帧的入口高度恢复操作数栈，缺失值用未知操作数占位。若语法恢复导致实参数量缺项，仍检查目标类型。坏过程头沿用符号表的隐藏恢复作用域，其过程体照常接受语义检查。错误结果不提供 Module。S07 的 E3007 沿用现有 `kKnownZeroDivisor` 常量，直接常量零触发警告（区间从除号起点到除数末词终点）并保留 Div。外部传入 `ProvRegistry` 复用编号前须核对阶段（`Token`/`Parse`）与词法区间一致。

`tests/unit/test_ir_translator.cpp` 将四个 M0 样例的手写事件翻译为 Module，与手算表和回填顺序对照，再将 Module 和溯源表传给 D 后端。测试覆盖关闭和开启优化、静态链和 Display，以及 VM 的 E5000 运行时除零。规范事件录制与文法契约校验工具已迁至 [src/explain/README.md](../explain/README.md)。
