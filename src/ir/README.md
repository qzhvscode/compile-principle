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
| `finish_module(symbols)` | 检查函数栈与符号归档，返回主程序在首位、其余函数按过程 SymId 升序的 Module |

`PatchList` 只能由同一活跃函数使用。默认空链可用于任意函数，方便构造可选分支。越界、跨函数、已填跳转和非跳转位置会抛出带中文说明的 `std::logic_error`。修正失败原因后可重新调用，失败的回填不改动代码或账本。跳转目标使用 QuadIndex，Label 保留为独立标记。

## 账本与导出

`ledger()` 按调用顺序暴露只读记录。每项含 `seq`、`op`、`proc`、`prov`、`inputs`、`sites`、`target`、`changes`。三种原语都可传入溯源编号，默认 0。函数开启、直接发射已知目标的跳转等操作无需进账。

`ir_json.hpp` 提供 `quad_json(module)` 和 `backpatch_json(ledger)`。两者返回与 [JSON 契约](../../docs/schema.md) 对应的数组值，后续命令行可按需写入带版本号的对象。函数级 prov 当前为 0，每条四元式保留 emit 传入的编号。

`tests/unit/test_ir_core.cpp` 直接构建和逐条核对手写四元式及回填序列。解析事件、语义动作、S07 和 B→D 实跑由下一棒接入。
