# 第 6 章 语义分析与属性文法

- **负责人**：钱梓恒（B）
- **对应合规条目**：`C06`（说明与引用的联系）、`C07`（高效符号表）、`C08`（出错处理）、`C11`（非局部变量访问）、`C12`（参数匹配与传递）、`C13`（语法制导翻译）

本章说明 PL/0 Lens 中端语义分析模块的设计与实现，涵盖分层符号表、说明—引用对照表（`xref`）、静态语义检查矩阵（`S01`–`S12` 与 `E3001`–`E3012`）、属性文法形式化定义，以及基于贯穿例 `examples/fact.pl0` 的带注释分析树、属性依赖图与运行时对齐校验机制。核心源码位于 `src/sema/`、`src/explain/attribute_graph.{hpp,cpp}` 与 `src/pipeline/pipeline.cpp`。

---

## 6.1 分层符号表设计与操作复杂度

PL/0 支持过程嵌套定义与词法静态作用域，内层过程可以访问外层声明的常量、变量、形参和过程，同时允许内层声明遮蔽外层同名标识。为兼顾编译期快速查找与编译后期的全链路溯源查询（`symtab`、`xref`、`explain`、优化器与后端帧布局），`src/sema/symbol_table.hpp` 中的 `pl0::SymbolTable` 采用**「归档向量 + 作用域栈」双层结构**：

1. **永久归档表（`archive_`）**：类型为 `std::vector<Record>`，所有已声明符号按分配顺序赋予连续 `SymId`（`0, 1, 2, ...`）并永久保留。退出作用域时仅弹出查找栈，不销毁归档项，保证后续中间代码生成、代码优化、目标代码生成与按位置讲解始终能以 $O(1)$ 时间按 `SymId` 查回声明位置、层级、帧内偏移与引用明细。
2. **活跃作用域栈（`scopes_`）**：类型为 `std::vector<Scope>`，与过程嵌套深度一一对应。栈底为程序体作用域（归属合成或命名主程序过程 `SymId = 0`，声明层 `level = -1`，其内部成员位于第 `0` 层），每进入一个 `procedure` 压入一层 `Scope`。每个 `Scope` 维护：
   - `owner`：本层所属过程符号的 `SymId`；
   - `next_offset`：本层局部帧偏移计数器，从 `kFirstLocal = 3` 开始递增（跳过活动记录头部的静态链 SL、动态链 DL 与返回地址 RA 三个槽位）；
   - `names`：`std::unordered_map<NameId, SymId>`，用于同层 O(1) 判重与按层查找；
   - `declarations`：`std::vector<SymId>`，按声明先后记录本层所有符号，退出作用域时据此遍历检查 `S08` 未使用诊断。
3. **帧布局与层差计算**：
   - `Const` 符号仅保存编译期整数值 `value`，不占用运行栈槽位（`offset = null`）；
   - `Param` 与 `Var` 在同一过程帧中自偏移 `3` 起依次递增分配 `offset`，在 `block_ready()`（对应 `@block_ready` 动作）结算当前过程的 `frame_size = next_offset`；
   - 引用标识符时自栈顶向栈底逐层查 `Scope::names`，命中的栈深差即为静态链层差 `level_diff = current_depth - found_depth`，直接用于后续运行栈 `LOD`/`STO`/`CAL` 指令寻址与 `xref` 展示。
4. **遮蔽检测与错误恢复隔离**：
   - 声明时若本层 `names` 已存在同名项，报 `E3002`（重复声明）并附前次声明位置；若本层未冲突但外层存在可见同名项，仍完成声明，同时发出提示级诊断 `E3009`（遮蔽外层声明）；
   - 遇到重复或语法受损的过程头时，符号表压入带 `hidden = true` 标记的隐藏恢复符号作为过程体所有者，既保证过程体内部语句仍能正常接受后续语义检查，又不污染父作用域查找表、`xref` 与 `S08` 统计；
   - 解析失败但可绑定到某个错误种类符号的引用会记入 `failed_bindings_`（`struct FailedBinding`），供 `explain` 在含错程序下继续展示失败绑定原因。

下表汇总 `SymbolTable` 核心操作的时间与空间复杂度（设嵌套深度为 $d$，当前层声明数为 $m$，归档总符号数为 $N$，活跃作用域可见符号总数为 $V$）：

| 操作 | 方法签名 | 实现方式 | 时间复杂度 | 说明 |
|---|---|---|---|---|
| 开启/关闭作用域 | `begin_program` / `begin_proc` / `end_proc` | 压栈初始化 `Scope`；弹栈遍历 `declarations` 检查 `S08` | 压栈均摊 $O(1)$；弹栈 $O(m)$ | `archive_` 永久保留记录，不释放 `SymId` |
| 声明符号与偏移分配 | `declare_const` / `declare_var` / `declare_param` | 本层 `unordered_map` 查重 + 外层遮蔽扫描 + `archive_.push_back` | 均摊 $O(d)$（同层判重 $O(1)$） | `Var`/`Param` 顺次占 `next_offset++`；`Const` 不占槽 |
| 结算帧宽 | `block_ready()` | 将 `scopes_.back().next_offset` 写回 `owner` 的 `frame_size` | $O(1)$ | 在过程体 `begin` 前触发 |
| 标识符解析 | `resolve` / `resolve_call` | 自栈顶向栈底逐层查 `Scope::names`，未命中时扫描可见名做拼写建议 | 命中均摊 $O(d)$；未命中 $O(V)$ | 同时累加引用计数、读写标记与 `xref` 条目 |
| 按编号查符号 | `symbol(SymId)` / `hidden(SymId)` | 直接下标访问 `archive_.at(id)` | $O(1)$ | 供 IR、优化、后端与 `explain` 高频读取 |
| 导出说明—引用表 | `xref()` | 顺序遍历 `archive_`，跳过合成主程序与隐藏符号 | $O(N + R)$（$R$ 为总引用次数） | 保持确定性 `SymId` 升序 |

---

## 6.2 说明—引用对照表（`xref`）与贯穿例实测

说明—引用对照表（`xref`）将每个用户声明符号的定义位置、种类、层号、帧偏移与程序中所有读取（`read`）、写入（`write`）和调用（`call`）引用按源码顺序聚合，并逐条记录引用处的源码区间、溯源编号 `prov` 以及跨层静态链层差 `level_diff`。

对贯穿例 `examples/fact.pl0` 实跑 `pl0 dump examples/fact.pl0 --what=symtab,xref` 得到如下原样输出（基于 `main` 主干实测）：

```json
{"version":1,"profile":"basic","symtab":[{"id":0,"name_id":0,"name":"demo","kind":"Proc","scope":null,"level":-1,"offset":null,"value":null,"entry":null,"frame_size":5,"params":[],"use":{"references":0,"reads":0,"calls":0,"assigned":false},"array":null,"decl":{"file":0,"begin":{"line":1,"col":9,"offset":8},"end":{"line":1,"col":13,"offset":12}},"prov":4,"hidden":false},{"id":1,"name_id":1,"name":"max","kind":"Const","scope":0,"level":0,"offset":null,"value":10,"entry":null,"frame_size":null,"params":[],"use":{"references":1,"reads":1,"calls":0,"assigned":false},"array":null,"decl":{"file":0,"begin":{"line":2,"col":7,"offset":20},"end":{"line":2,"col":10,"offset":23}},"prov":11,"hidden":false},{"id":2,"name_id":2,"name":"n","kind":"Var","scope":0,"level":0,"offset":3,"value":null,"entry":null,"frame_size":null,"params":[],"use":{"references":3,"reads":2,"calls":0,"assigned":true},"array":null,"decl":{"file":0,"begin":{"line":3,"col":5,"offset":34},"end":{"line":3,"col":6,"offset":35}},"prov":15,"hidden":false},{"id":3,"name_id":3,"name":"r","kind":"Var","scope":0,"level":0,"offset":4,"value":null,"entry":null,"frame_size":null,"params":[],"use":{"references":4,"reads":2,"calls":0,"assigned":true},"array":null,"decl":{"file":0,"begin":{"line":3,"col":8,"offset":37},"end":{"line":3,"col":9,"offset":38}},"prov":19,"hidden":false},{"id":4,"name_id":4,"name":"fact","kind":"Proc","scope":0,"level":0,"offset":null,"value":null,"entry":null,"frame_size":4,"params":[5],"use":{"references":2,"reads":0,"calls":1,"assigned":false},"array":null,"decl":{"file":0,"begin":{"line":4,"col":11,"offset":49},"end":{"line":4,"col":15,"offset":53}},"prov":23,"hidden":false},{"id":5,"name_id":5,"name":"k","kind":"Param","scope":4,"level":1,"offset":3,"value":null,"entry":null,"frame_size":null,"params":[],"use":{"references":3,"reads":3,"calls":0,"assigned":false},"array":null,"decl":{"file":0,"begin":{"line":4,"col":16,"offset":54},"end":{"line":4,"col":17,"offset":55}},"prov":27,"hidden":false}],"xref":[{"symbol":1,"name_id":1,"name":"max","kind":"Const","level":0,"offset":null,"decl":{"file":0,"begin":{"line":2,"col":7,"offset":20},"end":{"line":2,"col":10,"offset":23}},"prov":11,"references":[{"range":{"file":0,"begin":{"line":11,"col":10,"offset":172},"end":{"line":11,"col":13,"offset":175}},"prov":110,"use":"read","level_diff":0}]},{"symbol":2,"name_id":2,"name":"n","kind":"Var","level":0,"offset":3,"decl":{"file":0,"begin":{"line":3,"col":5,"offset":34},"end":{"line":3,"col":6,"offset":35}},"prov":15,"references":[{"range":{"file":0,"begin":{"line":10,"col":8,"offset":159},"end":{"line":10,"col":9,"offset":160}},"prov":100,"use":"write","level_diff":0},{"range":{"file":0,"begin":{"line":11,"col":6,"offset":168},"end":{"line":11,"col":7,"offset":169}},"prov":106,"use":"read","level_diff":0},{"range":{"file":0,"begin":{"line":11,"col":49,"offset":211},"end":{"line":11,"col":50,"offset":212}},"prov":135,"use":"read","level_diff":0}]},{"symbol":3,"name_id":3,"name":"r","kind":"Var","level":0,"offset":4,"decl":{"file":0,"begin":{"line":3,"col":8,"offset":37},"end":{"line":3,"col":9,"offset":38}},"prov":19,"references":[{"range":{"file":0,"begin":{"line":6,"col":20,"offset":85},"end":{"line":6,"col":21,"offset":86}},"prov":53,"use":"write","level_diff":1},{"range":{"file":0,"begin":{"line":7,"col":34,"offset":125},"end":{"line":7,"col":35,"offset":126}},"prov":87,"use":"write","level_diff":1},{"range":{"file":0,"begin":{"line":7,"col":39,"offset":130},"end":{"line":7,"col":40,"offset":131}},"prov":79,"use":"read","level_diff":1},{"range":{"file":0,"begin":{"line":11,"col":59,"offset":221},"end":{"line":11,"col":60,"offset":222}},"prov":146,"use":"read","level_diff":0}]},{"symbol":4,"name_id":4,"name":"fact","kind":"Proc","level":0,"offset":null,"decl":{"file":0,"begin":{"line":4,"col":11,"offset":49},"end":{"line":4,"col":15,"offset":53}},"prov":23,"references":[{"range":{"file":0,"begin":{"line":7,"col":21,"offset":112},"end":{"line":7,"col":25,"offset":116}},"prov":72,"use":"call","level_diff":1},{"range":{"file":0,"begin":{"line":11,"col":44,"offset":206},"end":{"line":11,"col":48,"offset":210}},"prov":139,"use":"call","level_diff":0}]},{"symbol":5,"name_id":5,"name":"k","kind":"Param","level":1,"offset":3,"decl":{"file":0,"begin":{"line":4,"col":16,"offset":54},"end":{"line":4,"col":17,"offset":55}},"prov":27,"references":[{"range":{"file":0,"begin":{"line":6,"col":8,"offset":73},"end":{"line":6,"col":9,"offset":74}},"prov":35,"use":"read","level_diff":0},{"range":{"file":0,"begin":{"line":7,"col":26,"offset":117},"end":{"line":7,"col":27,"offset":118}},"prov":63,"use":"read","level_diff":0},{"range":{"file":0,"begin":{"line":7,"col":43,"offset":134},"end":{"line":7,"col":44,"offset":135}},"prov":82,"use":"read","level_diff":0}]}]}
```

将上述实测结果整理为便于查阅的符号与引用对照摘要如下：

| `SymId` | 名字 | 种类 | 所属作用域 | `level` | `offset` / `value` / `frame_size` | 声明位置 | 引用位置、用途与层差（`xref`） |
|---|---|---|---|---|---|---|---|
| `s0` | `demo` | `Proc` | `null` | `-1` | `frame_size = 5` | `1:9–1:13` | 程序体主过程，不列入 `xref` |
| `s1` | `max` | `Const` | `s0` | `0` | `value = 10` | `2:7–2:10` | `11:10 read (lv_diff=0)` |
| `s2` | `n` | `Var` | `s0` | `0` | `offset = 3` | `3:5–3:6` | `10:8 write (0)`、`11:6 read (0)`、`11:49 read (0)` |
| `s3` | `r` | `Var` | `s0` | `0` | `offset = 4` | `3:8–3:9` | `6:20 write (1)`、`7:34 write (1)`、`7:39 read (1)`、`11:59 read (0)` |
| `s4` | `fact` | `Proc` | `s0` | `0` | `frame_size = 4`, `params = [s5]` | `4:11–4:15` | `7:21 call (1)`（递归自调）、`11:44 call (0)` |
| `s5` | `k` | `Param` | `s4` | `1` | `offset = 3` | `4:16–4:17` | `6:8 read (0)`、`7:26 read (0)`、`7:43 read (0)` |

表中清晰体现了静态链层差语义：`fact` 内部（第 1 层）读写外层全局变量 `r`（第 0 层）与递归调用自身 `fact`（声明于第 0 层）时，层差均为 `1`；而在 `demo` 主体（第 0 层）读取 `r` 和调用 `fact` 时，层差为 `0`。同时注意 `s4` 的 `use.calls = 1` 仅计入来自外部作用域的调用（用于 `S08` 判定：仅有递归自调而从未被外部调用的过程仍应报未使用），而 `use.references = 2` 与 `xref` 忠实记录全部 2 处调用。

---

## 6.3 静态语义检查矩阵（`S01`–`S12` 与 `E3001`–`E3012`）

依照实现方案 §6.2 与 `docs/error-codes.md`，语义阶段错误编号统一归属 `3xxx` 段。当前代码库中，**PL/0 严格前端已完整实现 `S01`–`S08`（对应 `E3001`–`E3009`）**，**`S09`–`S12` 在 PL/0 侧尚未实现**，而 C− 双语言前端在 `src/cminus/sema.{hpp,cpp}` 中实现了针对 C− 类型、数组与函数入口的扩展诊断 **`E3010`–`E3012`**。下表如实列出全部规则的实现状态、级别、触发语义及实测负例路径：

| 规则 | 编号 | 级别 | 语言范围 | 实现状态 | 检查内容与触发条件 | 仓库实测负例路径 |
|---|---|---|---|---|---|---|
| `S01` | `E3001` | 错误 | PL/0、C− | **已实现** | 使用未声明的标识符（支持基于编辑距离的拼写建议） | `tests/cases/errors/e3001_undeclared`；`tests/cminus/sema/e3001_*.cm` |
| `S02`（重定义） | `E3002` | 错误 | PL/0、C− | **已实现** | 同一作用域内重复声明同名符号（附前次声明位置） | `tests/cases/errors/e3002_duplicate`；`tests/cminus/sema/e3002_*.cm` |
| `S02`（遮蔽） | `E3009` | 提示 | PL/0、C− | **已实现** | 内层作用域声明遮蔽外层可见同名符号（附外层位置） | `tests/cases/errors/e3009_shadowing`；`tests/cminus/sema/e3009_*.cm` |
| `S03` | `E3003` | 错误 | PL/0、C− | **已实现** | 赋值或 `read` 目标不可写（如常量、过程、C− 数组名或调用结果） | `tests/cases/errors/e3003_not_writable`；`tests/cminus/sema/e3003_*.cm` |
| `S04` | `E3004` | 错误 | PL/0、C− | **已实现** | `call` 或函数调用目标不是过程/函数（如变量、常量、数组） | `tests/cases/errors/e3004_not_callable`；`tests/cminus/sema/e3004_*.cm` |
| `S05` | `E3005` | 错误 | PL/0、C− | **已实现** | 过程名或 `void` 函数调用结果用于值表达式/条件表达式 | `tests/cases/errors/e3005_not_a_value`；`tests/cminus/sema/e3005_*.cm` |
| `S06` | `E3006` | 错误 | PL/0、C− | **已实现** | 实参数量不匹配，或 C− 中标量/数组传递方式不匹配 | `tests/cases/errors/e3006_argument_mismatch`；`tests/cminus/sema/e3006_*.cm` |
| `S07` | `E3007` | 警告 | PL/0、C− | **已实现** | 编译期已知除数为零：PL/0 在右操作数已知为常量 `0` 时触发 `E3007` 告警，包括直接字面量 `0`、`(0)` 和值为 `0` 的命名常量；不做算术表达式折叠，因此 `4 / (1 - 1)` 与 `4 / (-0)` 在编译期不告警，运行期报 `E5000`；C− 支持常量折叠判零；两者均不改变运行语义，仍保留 `Div` 交运行时报 `E5000` | `tests/cases/errors/e3007_div_zero`；`tests/cminus/sema/e3007_*.cm` |
| `S08` | `E3008` | 警告 | PL/0 | **已实现** | 作用域结束时符号无引用、变量只写不读或过程从未被外部调用 | `tests/cases/errors/e3008_unused` |
| `S09` | 未登记 | 警告 | PL/0 | **尚未实现** | 变量可能未赋值即使用（依赖 C 侧 CFG 与到达定值数据流分析） | 缺（跨阶段接口约定见 `docs/error-codes.md`） |
| `S10`（PL/0 扩展） | 未登记 | 错误 | PL/0 `--ext=array` | **尚未实现** | PL/0 数组扩展的常量下标越界与维数检查（PL/0 侧暂无 `--ext=array` 语法） | 缺（C− 侧同类检查已通过 `E3010` 独立实现） |
| `S11`（PL/0 扩展） | 未登记 | 警告 | PL/0 `--ext=func` | **尚未实现** | PL/0 函数扩展经由数据流分析检查可能未写返回值路径（PL/0 侧暂无 `--ext=func`） | 缺（C− 侧结构性检查已通过 `E3011` 独立实现） |
| `S12` | 未登记 | 警告 | PL/0 | **尚未实现** | 不可达语句诊断（依赖 C 侧 CFG 可达性分析回传 `DiagSink`） | 缺（跨阶段接口约定见 `docs/error-codes.md`） |
| C− 数组与类型检查 | `E3010` | 错误 | C− | **已实现** | `void` 变量/形参声明、非正数组长度、数组名当标量、标量下标访问、常量下标越界 | `tests/cminus/sema/e3010_*.cm`（5 个负例） |
| C− 返回值与返回路径 | `E3011` | 错误 / 警告 | C− | **已实现** | `void` 函数带值返回、`int` 函数无值返回报错误；`int` 函数末尾结构性缺少 `return` 按警告上报（近似检查，不阻止运行） | `tests/cminus/sema/e3011_*.cm`（3 个负例） |
| C− 程序入口约束 | `E3012` | 错误 | C− | **已实现** | 缺少 `main`、`main` 非末尾声明、`main` 返回非 `void` 或带形参 | `tests/cminus/sema/e3012_*.cm`（4 个负例） |

C− 语义负例目录 `tests/cminus/sema/` 共收录 **29 个** `.cm` 测试程序，完整覆盖 `E3001`–`E3007` 与 `E3009`–`E3012`，由 `tests/unit/test_cminus_sema.cpp` 驱动校验。

关于 `S09`–`S12` 的跨阶段扩展边界：`docs/error-codes.md` 已明确约定 `src/opt/` 不反向依赖 `src/sema/`，未来若补齐到达定值或不可达语句诊断，C 侧只读消费 `const pl0::Module&` 并通过依赖注入写入共享 `DiagSink&`，再借 `ProvRegistry::source_of(q.prov)` 回溯精确源码位置。本版本不做夸大，上述四项 PL/0 侧检查均如实标为尚未实现。

---

## 6.4 属性文法形式化定义

在高级档位（`--profile=advanced`）下，中端通过 `src/ir/bottom_up.cpp` 与 `src/explain/attribute_graph.{hpp,cpp}` 同步构建属性实例与属性依赖 DAG，将 LL(1) 规范语法树上的继承属性（自顶向下/自左向右传递）与综合属性（自底向上归约汇总）显式物化，直接支撑课程设计要求的带注释分析树与属性依赖图展示。

下表给出本系统实现的属性文法形式化定义（全部属性名、归属节点与依赖规则均严格对齐 `src/pipeline/pipeline.cpp` 的 `attribute_owner()` 与 `attribute_graph` 真实导出）：

| 属性名 | 属性类别 | 归属语法树节点 | 核心语义规则与依赖关系 | 作用 |
|---|---|---|---|---|
| `lexeme` | 词法综合 | `IDENT`、`INTEGER` 终结符 | 由词法记号直接提供拼写或整数字面量文本 | 表达式解析与声明命名输入 |
| `offset` | 继承/综合 | `VarItem`、`VarTail`、`FormalItem`、`FormalTail` | 首项取 `kFirstLocal = 3`；后续按 `offset := previous.offset + 1` 或 `offset := parent.offset` 传递 | 帧内形参与局部变量槽位分配 |
| `op` | 综合 | `SignOpt`、`RelOp`、`AddOp`、`MulOp` 及其运算符词法子节点 | `op := token.op` | 向上传递一元符号、关系运算符与算术运算符 |
| `place` | 综合 | `Factor`、`Term`、`Exp`、`AddTail`、`MulTail`、`ActualItem`、`Condition`、`@apply_sign`、`@additive`、`@multiplicative` | `Factor.place := resolve(lexeme)` 或 `integer(lexeme)`；二元运算 `place := op(inh, rhs.place)` 分配临时量 `t0, t1, ...`；空尾产生式 `place := inh` | 传递子表达式的存放位置（符号、常量或临时量） |
| `inh` | 继承 | `AddTail`、`MulTail` | `inh := $0.place`（将左操作数位置继承给右递归尾产生式） | 在消除左递归后的 LL(1) 表达式文法中保持左结合求值 |
| `truelist`、`falselist` | 综合 | `Condition` | `truelist := makelist(Exp1 op Exp2)`；`falselist := makelist(j)`（依赖左表达式 `place`、`RelOp.op` 与右表达式 `place`） | 传递条件表达式的真出口与假出口待回填跳转链 |
| `M.quad` | 综合（标记） | `@if_then`、`@if_else`、`@while_head`、`@while_do`、`;`（属 `StatementTail`）及归约后的 `ElseOpt`、`Statement`、`ProcItem`、`Prog`、`Body`、`StatementTail` | 在当前四元式位置记录 `nextquad()` | 为拉链回填提供分支入口、循环头与过程出口的目标四元式编号 |
| `N.nextlist` | 综合（标记） | `@if_else`、`ElseOpt` | 在 `then` 分支末尾发射无条件待填跳转 `j - - _` 并生成单元素链 | 收集 `if-then-else` 中 `then` 结束跳过 `else` 的跳转位置 |
| `first` | 综合 | `StatementTail` | `Tail.first := M.quad` | 记录顺序语句列表中后续语句块的起始四元式编号 |
| `nextlist` | 综合 | `Statement`、`StatementTail`、`ElseOpt`、`Body`、`Block` | `if-else` 处 `S.nextlist := merge(S1.nextlist, N.nextlist, S2.nextlist)`；顺序与块结构向上透传 | 汇总语句/语句块执行完成后需要回填出口的跳转链 |
| `patched.*` | 回填结果（综合） | `Statement`、`StatementTail`、`Body`、`ProcItem`、`Prog` | 依赖原待填链与 `M.quad`，经由 `backpatch(list, M.quad)` 标记为 `is_backpatch = true` 边 | 显式记录拉链回填动作（形如 `[1] -> @3`）并关联回填账本序号 |

---

## 6.5 带注释分析树、属性依赖图与节点对齐校验

### 6.5.1 贯穿例 `examples/fact.pl0` 图示与原样节选

对 `examples/fact.pl0` 在高级档位下实跑 `pl0 dump examples/fact.pl0 --profile=advanced --what=annotated_tree,attribute_graph`，共得到：

- **具体分析树节点**：`252` 个（涵盖 `Rule` 产生式节点、`Token` 词法节点与 `Marker` 语义动作节点）；
- **属性实例**：`185` 条；
- **属性依赖边**：`151` 条，其中 **`6` 条为回填边（`is_backpatch: true`）**，分别对应自底向上回填账本 `seq = 3, 4, 7`（`fact` 过程 `if` 的真链、假链与过程出口链）和 `seq = 11, 12, 15`（`demo` 主程序 `if` 的真链、假链与程序出口链）。

为兼顾纸质报告单页 A4 可读性与电子版完整细节，正文采用由 `tools/report/figures.py` 直接从本次 `pl0 dump` JSON 生成的打印版局部子图，电子版完整全图见文末链接：

![fact 过程 if 条件与 then 分支带注释分析树（打印版局部图）](../figures/fact_annotated_tree_if.svg)

*图 6-1 `examples/fact.pl0` 中 `fact` 过程第 6 行 `if` 条件（`k <= 1`）与 `then` 分支（`r := 1`）的带注释分析树局部图（41 个节点、挂载 37 条属性，单页 A4 可直接打印；完整 252 节点电子版全图见 [fact_annotated_tree.svg](../figures/fact_annotated_tree.svg)，对应抽象语法树局部图见 [fact_ast_if.svg](../figures/fact_ast_if.svg)）。*

![fact 过程 if 语句控制流回填属性依赖子图（打印版局部图）](../figures/fact_attribute_graph_if.svg)

*图 6-2 `examples/fact.pl0` 中 `fact` 过程 `if` 语句的控制流与回填属性依赖子图（7 个属性实例、6 条依赖边，含 2 条虚线回填边 `backpatch(truelist, M.quad)` 与 `backpatch(falselist, M.quad)`，单页 A4 可直接打印；完整 185 属性 / 151 边电子版全图见 [fact_attribute_graph.svg](../figures/fact_attribute_graph.svg)）。*

以下为 `pl0 dump examples/fact.pl0 --profile=advanced --what=annotated_tree,attribute_graph` 中 `fact` 过程 `if k <= 1 then r := 1 else ...` 处真实 JSON 节选（原样摘取关键属性实例与回填依赖边）：

```json
// annotated_tree.attributes（节点 47=Condition, 70=@if_then, 84=ElseOpt, 45=Statement）
{"id":33,"node":47,"name":"truelist","value":"[1]"},
{"id":34,"node":47,"name":"falselist","value":"[2]"},
{"id":35,"node":70,"name":"M.quad","value":"3"},
{"id":47,"node":86,"name":"N.nextlist","value":"[4]"},
{"id":48,"node":86,"name":"M.quad","value":"5"},
{"id":95,"node":84,"name":"N.nextlist","value":"[4]"},
{"id":96,"node":84,"name":"M.quad","value":"5"},
{"id":98,"node":45,"name":"patched.truelist","value":"[1] -> @3"},
{"id":99,"node":45,"name":"patched.falselist","value":"[2] -> @5"},
{"id":100,"node":45,"name":"nextlist","value":"[4]"},
{"id":104,"node":26,"name":"M.quad","value":"10"},
{"id":105,"node":26,"name":"patched.nextlist","value":"[4] -> @10"}

// attribute_graph.edges（fact 过程的 3 条回填边，is_backpatch = true）
{"from":35,"to":98,"rule":"backpatch(truelist, M.quad)","is_backpatch":true,"patch":{"seq":3,"proc":4,"target":3,"sites":[1]}},
{"from":96,"to":99,"rule":"backpatch(falselist, M.quad)","is_backpatch":true,"patch":{"seq":4,"proc":4,"target":5,"sites":[2]}},
{"from":104,"to":105,"rule":"backpatch(nextlist, M.quad)","is_backpatch":true,"patch":{"seq":7,"proc":4,"target":10,"sites":[4]}}
```

可以看到，属性 `33`（`Condition.truelist = [1]`）与属性 `35`（`@if_then.M.quad = 3`）共同流入属性 `98`（`Statement.patched.truelist = [1] -> @3`），与自底向上回填账本 `seq = 3` 一一对应；而 `fact` 过程结束时 `ProcItem`（节点 26）记录 `M.quad = 10`（指向 `ret`），将 `nextlist = [4]` 回填为 `@10`，形成闭环。

### 6.5.2 运行时节点对齐与无环校验机制

由于具体分析树由事件录制器经 `explain::build_parse_tree()` 构建，而属性依赖图由 `ir::BottomUpTranslator` 在归约时同步写入，两者分别递增生成节点编号。为防止文法动作变更导致属性挂错节点，系统在运行期设置了两道硬性不变量校验：

1. **属性求值拓扑单调校验（`AttributeGraph::connect`）**：位于 `src/explain/attribute_graph.cpp:75–79`，每添加一条依赖边 `from -> to` 时强制断言 `from < to && to < attributes_.size()`，否则抛出异常「属性依赖不符合求值顺序」，从数据结构层面保证属性依赖图严格为无环 DAG 且与单遍求值序一致；
2. **分析树节点归属校验（`validate_attribute_alignment`）**：位于 `src/pipeline/pipeline.cpp:52–112`，在高级档位编译结束导出前，对 `attribute_graph` 中每一条属性逐一检查 `attr.node < tree.size()` 并调用 `attribute_owner(tree, tree[attr.node], attr.name)` 核对其节点种类（`Rule` / `Token` / `Marker`）与具体非终结符/动作名是否与属性文法表完全匹配。一旦发现越界或归属不符，立即记入 `result.violations` 并重置 `result.attribute_graph`，绝不向用户或图表生成器输出错位数据。

---

## 6.6 可复现命令

以下命令均在仓库根目录执行（将 `pl0` 替换为实际构建产物路径，如 `build/bin/pl0`）：

```sh
# 1. 导出贯穿例符号表与说明—引用对照表（JSON）
pl0 dump examples/fact.pl0 --what=symtab,xref

# 2. 导出高级档位带注释分析树与属性依赖图（JSON）
pl0 dump examples/fact.pl0 --profile=advanced --what=annotated_tree,attribute_graph

# 3. 验证单条 PL/0 语义负例（如 S01 未声明与 S07 常量除零警告）
pl0 build tests/cases/errors/e3001_undeclared/prog.pl0
pl0 build tests/cases/errors/e3007_div_zero/prog.pl0

# 4. 验证 C− 语义负例（如 E3010 常量下标越界与 E3012 入口约束）
pl0 build --lang=cminus tests/cminus/sema/e3010_const_oob.cm
pl0 build --lang=cminus tests/cminus/sema/e3012_no_main.cm

# 5. 使用手算核对工具核对阶乘贯穿例标准答案（实测 21/21 通过），并查看 symtab/xref 等核对帮助
pl0 check examples/fact.pl0 --what=quad --answer tests/cases/m0/fact_recursive/expected-quads.md
pl0 help check
```
