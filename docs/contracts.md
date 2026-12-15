# 公共契约（M0）

> 状态：**草案**。在 M0 契约会上逐节讨论，四人签字后定稿。定稿前可以随意改；定稿后改动走[变更流程](#变更流程)。
>
> 代码即契约：本文件解释设计意图，数据结构的准确定义以 `include/pl0/*.hpp` 为准；编号类内容由 `tests/unit/test_contracts.cpp` 锁定。

| 节 | 内容 | 头文件 | 主持 | 状态 |
|---|---|---|---|---|
| §1 | 源码位置 | `source.hpp` | A | 草案 |
| §2 | 单词与种别码 | `token.hpp` | A | 草案 |
| §3 | 诊断与错误编号 | `diag.hpp`、[error-codes.md](error-codes.md) | A | 草案 |
| §4 | 事件流与语义动作 | `event.hpp` | A、B | 草案 |
| §5 | 符号表项 | `symbol.hpp` | B | 草案 |
| §6 | 四元式与 pass 接口 | `quad.hpp` | B、C | 草案 |
| §7 | 溯源 | `prov.hpp` | B | 草案 |
| §8 | 指令、OPR 子码、活动记录、调用约定 | `instr.hpp` | D | 编号已按大纲锁定 |
| §9 | 运行语义 | [language-spec.md](language-spec.md) | B | 草案 |
| §10 | JSON 导出格式 | [schema.md](schema.md) | B | 草案 |
| §11 | 工程约定 | [CONTRIBUTING.md](../CONTRIBUTING.md) | D | 草案 |

---

## §1 源码位置

- 行、列从 1 开始。列按 UTF-8 字节计，Tab 算 1 字节列。字节偏移从 0 开始，CRLF 占 2 字节且只换行一次，LF 占 1 字节。
- 区间为左闭右开 `[begin, end)`，EOF 和插入点用零宽范围。单文件 `file=0`，跨文件位置按文件编号区分。LSP 按原文换算列。

## §2 单词与种别码

- `TokenKind` 的值是种别码，现有 0–33 固定。兼容与扩展需要的新值只在 `Count_` 前追加。严格文法已由现有词类覆盖。
- 最长匹配，先扫完整标识符再查关键字。`lexeme` 保存源码原文，`Ident.value` 存驻留名字表中 0 起的 `NameId`，`Integer.value` 存整数，其余词类的值为 0。
- 非法字符合并报告后跳过，孤立冒号报告后跳过。溢出字面量保留 `Integer` 供语法分析，属性置 0 并报告 E1003。有错误时禁止执行。空白跳过，注释规则随扩展启用。

- C− 在 0–33 之后追加 `KwInt`、`KwVoid`、`KwReturn`、`LBracket`、`RBracket`、`LBrace`、`RBrace`，依次为 34–40。C− 的 `==`、`!=` 和 `=` 复用 `Eq`、`Ne` 和 `Assign`，`lexeme` 保留 C− 原文。PL/0 种别及词面原样保留。

## §3 诊断

- 各阶段只调用 `DiagSink::report`。诊断含编号、级别、源码区间、中文说明，可附英文、附注及替换建议。语法诊断使用当前超前词的完整区间，EOF 使用零宽区间。
- 编号和触发条件见 [错误编号表](error-codes.md)。存在 Error 或 Fatal 时禁止执行。Warning 和 Note 允许执行。
- 四个 A 侧引擎共用 `src/grammar/syntax_error`。终结符期待为单元素集合，非终结符期待按 FIRST 计算，可空时并入 FOLLOW。SLR 根据核心项和 ACTION 行确定可期待符号，OPG 在表达式优先分析时检出错误。语句、表达式和关系运算符的角色分别对应 E2010、E2009 和 E2011。
- 消息统一为「期待 …，读到 …」，词类采用中文，终结符采用词面。多元素集合按种别码顺序最多显示四项，排除当前超前词。
- 恐慌恢复按语句 FOLLOW、起始词及 `; end EOF` 同步，每次消费单词或退出当前规则，同一位置合并报告。

- 四引擎对拍的诊断门槛是首个词法或语法错误的编号与起始位置一致。完整诊断列表的差异计入统计，SLR 诊断重放顺序优化（N1）继续处理该差异。

## §4 事件流与语义动作

[严格文法](../grammar/pl0.grammar) 定义规范事件序列。选择一条产生式后，先发 `Enter`，按右部从左到右发事件，最后发同编号的 `Exit`。ε 分支也有 Enter/Exit。Enter/Exit 的 `id` 存 `NontermId` 的数值。编号从 1 起，按文法左部首次出现顺序，0 保留。名称由 `nonterm_name` 返回。分析引擎内部辅助规则及标记没有独立事件。

默认前端为 A 的递归下降引擎（`rd`），`ll1`、`slr`、`opg` 接入同一管线。
`StrictParser` 保留为 `--parser=strict` 对照基准。

- `Token` 在真实单词被文法匹配时发出（含 EOF），`id=0`，区间等于单词区间。超前看、内部移进日志和恢复时跳过的单词不产生规范 Token。接收器如要留存单词，须在回调中复制。
- `Enter` 以当前超前词起点为零宽锚点。`Exit` 以本规则最后一个真实单词的终点为零宽锚点，空规则沿用进入点。
- `Action` 在右部的 `@` 标记处发出，`id` 为 `ActionId`。锚点取此前最后一个真实单词的终点。转译器据当前产生式帧保存声明名称、赋值目标、运算符和表达式结果。括号中的表达式结果直接上传，列表内每次运算立即归并累加值，确保左结合。
- `Error` 在语法诊断上报之后、任何恢复动作之前发出，`id` 为 2xxx 编号，区间与诊断一致。缺失词恢复不发合成 Token，依赖缺失词或错误子树属性的动作跳过，退出时保持 Enter/Exit 成对。恢复期间的最后一个真实单词是最后一个已发出的 `Token` 事件。跳过的词不计入锚点。
- RD 和 LL(1) 按标记处发射。SLR 的中间动作可降为唯一的 ε 标记归约（M 记位置，N 发跳转）；SLR(1) 和算符优先引擎（OPG）输出与基准相同的规范先序事件流，可先缓冲或建树后重放。OPG 的表达式和条件必须映射回严格文法。对词法、语法合法的输入比较规范事件、未优化四元式、回填记录、符号表和交叉引用（xref），比较时忽略溯源编号。错误输入比较首条词法或语法诊断的编号和起始位置。恢复跳词不发 Token，错误后仍须按栈顺序闭合产生式。

| 编号 | 枚举 | 文法标记 | 动作 |
|---|---|---|---|
| 1 | `ProgramBegin` | `@program_begin` | 登记主程序并进入 §5 的 0 层作用域 |
| 2 | `ProgramEnd` | `@program_end` | 发射主程序 `Ret`，结清跳转并退出作用域 |
| 3 | `DeclareConst` | `@declare_const` | 以声明名称和无符号整数字面量登记常量 |
| 4 | `DeclareVar` | `@declare_var` | 登记变量并分配本帧偏移 |
| 5 | `ProcBegin` | `@proc_begin` | 在父作用域登记过程名，并进入过程作用域 |
| 6 | `DeclareParam` | `@declare_param` | 按出现顺序登记值参，先于局部变量分配偏移 |
| 7 | `BlockReady` | `@block_ready` | 声明区结束，发射当前函数的 `Enter` |
| 8 | `ProcEnd` | `@proc_end` | 发射过程 `Ret`，结清跳转并恢复父作用域 |
| 9 | `Assign` | `@assign` | 检查左值并发射 `Assign` |
| 10 | `IfThen` | `@if_then` | 将条件真链回填到 then 体 |
| 11 | `IfElse` | `@if_else` | 发射 then 体跳过 else 的 `Jmp`，将假链回填到 else 体 |
| 12 | `IfEnd` | `@if_end` | 把未带 else 的假链或带 else 的跳过链回填到下一条 |
| 13 | `WhileHead` | `@while_head` | 记录求条件前的 `nextquad` |
| 14 | `WhileDo` | `@while_do` | 将条件真链回填到循环体 |
| 15 | `WhileEnd` | `@while_end` | 发射回到循环头的 `Jmp`，将假链回填到下一条 |
| 16 | `Argument` | `@argument` | 按源序保存实参值，等待当前调用的参数检查 |
| 17 | `Call` | `@call` | 用调用名称及实参序列检查签名，依次发射 `Param` 后发射 `Call` |
| 18 | `Read` | `@read` | 检查可写目标并发射 `Read` |
| 19 | `Write` | `@write` | 取表达式结果并发射 `Write` |
| 20 | `Compare` | `@compare` | 消费两个表达式和关系运算符，发射条件跳转与假链跳转 |
| 21 | `TestOdd` | `@test_odd` | 发射 `Odd`，以 `Jz` 形成假链，再用 `Jmp` 形成真链 |
| 22 | `ApplySign` | `@apply_sign` | 首项之前存在负号时发射 `Neg`，其余情况保留首项 |
| 23 | `Additive` | `@additive` | 用保存的加减号和当前项更新表达式累加值 |
| 24 | `Multiplicative` | `@multiplicative` | 用保存的乘除号和当前因子更新项的累加值 |
| 25 | `LoadName` | `@load_name` | 查找因子名称，记录读取引用并返回 `Sym` 或常量值 |
| 26 | `LoadInteger` | `@load_integer` | 把整数因子属性作为 `Const` 操作数 |

### 解析引擎接入

接口位于 `include/pl0/parser_engine.hpp` 的 `pl0` 命名空间，四个 A 侧解析引擎已由 A3（PR #30）统一接入。

```cpp
class TokenStream {
 public:
  virtual ~TokenStream() = default;
  virtual Token next() = 0;
};

class ParserEngine {
 public:
  virtual ~ParserEngine() = default;
  virtual void parse(TokenStream& tokens, EventSink& sink, DiagSink& diags) = 0;
};
```

引擎通过 `next()` 获取词法单词，自行管理超前看与恢复，并按本节约定向 `sink` 发事件、向 `diags` 报诊断。事件中的 Token 必须保留流发出的范围和 `prov`，以便回溯和索引。重复读取 EOF 返回同一个单词及编号。恢复中跳过的词仍占词法序列下标。

`StatementTail` 中移进 `;` 时可记录 `M.quad = nextquad`，等价于分隔符后的 LR ε 标记。自底向上翻译以规范 `Exit` 作为综合属性的归约点。

### C− 事件编号

C− 复用 `Event` 与 `EventKind`。`CmNontermId` 和 `CmActionId` 各从 1001 起，
分别由改写文法左部首次出现顺序和 `cminus_event.hpp` 动作表确定。`cm_nonterm_name`
和 `cm_action_name` 用于显示。动作 `program_begin` 位于首个单词之前，锚定首个超前词起点；
其余动作、进入、退出、错误事件沿用本节的区间约定。C− Error 事件使用共享的 E2xxx 诊断编号。

## §5 符号表项

- `NameId` 标识词法名字，`SymId` 标识一次声明，在模块归档表中保持稳定。作用域栈每层保存 `NameId → SymId`，退出时弹出查找表并保留归档。同一作用域按作用域标识判断，两处平级过程即使层数相等也各有自己的局部作用域。`scope` 记录声明归属的过程符号。
- 主程序使用合成符号 `SymId=0`，`kind=Proc`，`name` 为程序名，`level=-1`，`scope=kNoSym`。它无父作用域，过程体层数为声明层加 1，即 0。合成符号不进入 `xref` 和 S08 检查。程序名不登记进任何作用域查找表，未另行声明时 `call <程序名>` 报 S01，允许声明与程序名同名的变量。普通过程符号登记在父作用域，过程体层数同样为声明层加 1。最近声明优先，可自递归，按源码次序可见，无前向声明。引用层差为引用点层数减声明层数。
- 形参和局部变量从偏移 3 开始依次分配，先形参后变量。`params` 按声明顺序保存形参符号，形参种类由对应符号项给出。常量不占帧槽。`Function.proc` 关联过程符号和其四元式，`entry` 为独立的入口标记，机器地址由后端分配。
- `use.references` 统计名称已绑定到该符号的引用次数（含用途不符或实参数量错误等失败绑定，用于抑制多余的 S08“未使用”告警）；`reads`、`calls` 与 `xref` 仅统计成功绑定，其中 `calls` 仅计调用点不在该过程自身过程体内（含其内层嵌套过程）的外部调用，`assigned` 表示有源码写入（赋值或 read）。S08 据此区分未使用、只写不读和未被调用（过程若已存在来自其过程体及内层嵌套过程外部的调用尝试，包括 S06 实参数量不匹配，不重复报“从未被调用”），跳过合成主程序项与隐藏恢复符号。`ArrayInfo` 暂存维度上下界和元素大小，严格模式为空，不计算数组存储布局。

## §6 四元式与 pass 接口

- `Function.code` 从 0 编号。`Jmp`、`JEq…JGe`、`Jz` 的 `res` 用 `Operand::Kind::QuadIndex` 直接指向**同一函数**的四元式下标。待回填统一用 `None`。直接下标对应课件的 nextquad 和回填原语，也避免解析第二张标号表。`QOp::Label` 和 `Operand::Kind::Label` 保留作优化与后端标记，与跳转下标分别编码。
- [方案 §7.3](plan/02_课程设计实现方案.md#73-手算标准例递归阶乘) 只展示 `fact` 的下标 1–10，展示编号 = 函数内四元式下标 + 99。下标 0 的 `Enter` 不在 §7.3 展示表中。四元式的跳转目标也按同一个式子换算。临时量按本契约从 `t0` 起编号，方案中的 `t1`、`t2` 分别对应 `t0`、`t1`。完整的 `fact` 与主程序序列见[递归阶乘契约手算标准](../tests/cases/m0/fact_recursive/expected-quads.md)。
- `makelist(i)` 记录单个未回填位置。`merge(p,q)` 按先 p 后 q 拼接同函数、不重复的位置。`backpatch(p,i)` 检查每处都是该函数内尚未填写的跳转，再直接改写各处 `res`，一处只填一次。生成期间允许目标等于当前 `code.size()`，它指下一条即将发射的四元式。函数以 `Ret` 收尾后所有目标必须落在 `[0, code.size())`，且不得有未填位置。账本记录每次操作的原链、结果与修改前后值。
- 普通关系条件发射关系跳转（真）和 `Jmp`（假）。`odd` 先生成 0/1，再发 `Jz`（假）和 `Jmp`（真）。嵌套语句持有各自的待填链。没有代码的后继位置最终落到其后第一条指令，函数最后落到 `Ret`。
- `Enter.a1` 和 `Call.a1` 为过程符号，`Call.a2` 为实参数量。每条 `Param.a1` 记录一个实参，按源序紧邻对应 `Call` 前发射。`Sym` 用模块级符号编号，`Temp` 按函数自 0 编号。`Read.res` 是写入目标，`Write.a1` 是输出值。
- 扩展四元式仅在 `QOp::Nop`（23）之后依次追加 6 个操作，既有 0–23 编号保持不变：
  - `RetVal`（24）：`(retval, v, -, -)`，将返回值写入当前帧返回槽（§8 的 `B-1`），主程序禁用；
  - `LoadIdx`（25）：`(loadidx, arr, idx, res)`、`StoreIdx`（26）：`(storeidx, arr, idx, v)`，面向 `SymKind::Array` 符号按 0 起下标读写一维数组，由后端插入 `BND` 运行时越界检查；
  - `AddrOf`（27）：`(addr, sym, -, res)`，取数组或变量符号的运行栈基址，供按地址传参（形参复用 `SymKind::RefParam`）；
  - `LoadInd`（28）：`(loadind, ptr, -, res)`、`StoreInd`（29）：`(storeind, ptr, v, -)`，按运行栈地址间接读写；对 `SymKind::RefParam` 数组形参做下标访问时，必须先按 `Add(ptr, idx, addr)` 计算目标单元运行栈地址，再发射 `LoadInd`/`StoreInd`，不得直接对 `RefParam` 发射 `LoadIdx`/`StoreIdx`；
  - 放宽 `Call` 的 `res` 语义：PL/0 过程调用保持 `res = None`；扩展/C− 带返回值函数调用允许将 `res` 设为接收返回值的 `Temp`（或可写符号），对应后端 `call proc argc %res`（按 §8 的 `INT 0,4` 预留返回槽并在返回后弹栈写入 `res`）。
- **C− 存储模型与翻译契约**：
  - 合成主程序函数（`proc 0`，`level 0`，合成符号 `SymId = 0`）持有全部全局变量与全局数组（`scope = 0, level = 0`），四元式固定为 `Enter`、`Call main 0`、`Ret`；
  - 每个 C− 函数声明在第 0 层（`int` 函数为 `SymKind::Func`，`void` 函数为 `SymKind::Proc`，`scope = 0, level = 0`），函数体为第 1 层（`level = 1`）；
  - 函数形参（`SymKind::Param` / `SymKind::RefParam`）自偏移 3 起依次分配，函数内所有局部变量与局部数组（含嵌套复合语句块内声明）均分配在当前函数帧内并紧接形参递增（块作用域仅约束名字查找，不复用帧槽）；全局与局部数组均携带 `ArrayInfo{dimensions=[{0, N-1}], element_size=1}`；
  - 全局作用域预置内置函数 `int input(void)` 与 `void output(int x)`（不占 `Module.symbols` 的 `Proc`/`Func` 项）：`input()` 直接翻译为 `(Read, -, -, %t)`（经核实 `compile_module`/`backend` 直接为临时量目标分配槽位并发射 `RED`），`output(e)` 翻译为 `(Write, e, -, -)`；
  - 命令行入口默认将 `.cm` 扩展名识别为 C−，也可通过 `--lang=pl0|cminus` 显式指定源语言；端到端用例 `meta.json` 支持可选字段 `"lang": "pl0" | "cminus"`（默认 `"pl0"`）。
- Pass 输入输出均为 `Module`。若重排或删除四元式，必须重映射全部跳转下标并保持入口与出口语义。保持可观察副作用及陷阱顺序，尤其是 `Call`、`Read`、`Write` 与可能除零的 `Div`/`Mod`。对 `Call` 保守地视所有变量失效，包括调用者自身的形参和局部变量，因为内层嵌套过程可以改写它们。已知值和以变量为运算对象的公共子表达式在 `Call` 之后都不得沿用。临时量只属于当前活动记录，不受影响；带返回值的 `Call` 同时对 `res` 定值。当函数包含任意扩展操作（24–29）或带结果 `Call` 时，优化器对该函数保守跳过优化并记录 `RemarkKind::Missed`，不改变既有 PL/0 的 `-O1/-O2` 行为。三元式/间接三元式/逆波兰式多形态导出当前仅支持 PL/0 基础四元式，遇到扩展操作或带结果 `Call` 时明确报错；`quad_json` 支持导出全部操作。具体 pass 签名与 remark 格式由 C 带到契约会。
- 三个共享手写样例见 [算术](../tests/cases/m0/arithmetic/expected-quads.md)、[分支循环](../tests/cases/m0/branch_loop/expected-quads.md)、[嵌套调用](../tests/cases/m0/nested_call/expected-quads.md)。

## §7 溯源

`ProvRecord` 包含 `id`（产物编号）、`stage`（阶段）、`range`（可选源码区间）和 `parents`（有序直接父节点编号）。每次编译使用一张注册表，编号从 1 连续分配，0 表示未登记。父节点先于子节点登记，父节点按首次出现顺序去重，形成有向无环图。校验失败不占号。回溯源码区间优先用自身区间，再按父节点顺序广度优先搜索。

| 阶段 | 直接来源 |
|---|---|
| Source | 源码区间 |
| Token | 源码区间，已有的 Source 节点可作为父节点 |
| Parse | 已登记的上游事件和相关 Token，无直接属性时可用最近的已发单词 |
| Symbol | 声明的 Parse 动作，区间取声明单词。xref 引用保留使用处的 Parse 编号 |
| Quad | 触发的 Parse 动作及操作数来源，包括单词、符号和生成临时量的四元式。Enter 和 Ret 引用过程符号 |
| Opt | 被改写的 Quad 或上一步的 Opt 记录 |
| PCode | Quad 或优化后的对应节点 |
| Wasm | Quad 或优化后的对应节点 |
| Run | 对应的 PCode 或其他目标代码 |

回填操作以 Parse 记录关联触发动作与被改写的跳转四元式。`makelist` 沿用该跳转的编号。出现错误后可继续登记 Token、Parse 和 Symbol，以便解释诊断；停止登记 Quad。各阶段登记来源，`src/explain` 负责查询，[prov JSON](schema.md#prov) 使用同一张编译内编号表。

在 C/D 登记各自阶段之前，P-code 指令可直接沿用四元式编号。翻译器交给后端的 `sources` 视图仍是 `ProvId → SourceRange`，只包含本翻译器发出的四元式与回填锚点。

现阶段由 D 的 driver 从 `backend::Program` 构造 `DownstreamRecord` 传入 `pipeline::explain_at`。P-code 项使用指令下标、反汇编文本、`instr.prov` 和已知的 `instr.line`。开启 VM 历史时可追加 Run 项，填步号、`pc=... 指令` 文本及该指令的 `prov`。指令下标和运行步号各自在同一报告内唯一。

`compile_module` 的可选参数 `ProvRegistry*` 以四元式 `prov` 为父节点登记 PCode 节点。`pl0 explain` 使用该参数；不传时指令沿用四元式编号。PCode 节点的区间由 `source_of` 回溯得到，Run 节点以 PCode 节点为父节点。按位置讲解通过溯源图自动纳入这两类节点，直接传入的同阶段同编号明细优先。

CLI 为 `pl0 explain --at L:C [--json] [--profile=advanced] file.pl0` 和 `pl0 explain E3001`。前者由 driver 打开事件录制（C− 源文件走 `pipeline::explain_cminus_at`；C− 目前只支持 basic 档位，加 `--profile=advanced` 会报暂不支持），A 的 LSP 悬停复用 `pipeline::ExplainIndex::explain_at`。JSON 见[讲解视图](schema.md#explain)。

## §8 指令与调用约定（编号已按大纲锁定）

**指令**：`LIT OPR LOD STO CAL INT JMP JPC RED WRT` 十条，顺序与大纲一致；`LDA LDI STI` 为扩展指令，仅在使用扩展四元式时出现，目前来自 C− 或手写的扩展 `.ir`，反汇编标注“[扩展]”。

**OPR 子码**：0 返回，1 取负，2 加，3 减，4 乘，5 除，6 odd，7 mod（扩展），8 =，9 <>，10 <，11 >=，12 >，13 <=；14–16 保留。

**活动记录**（相对基址 B）：

```
B−1   返回值槽（仅在使用扩展四元式时出现，目前来自 C− 或手写的扩展 .ir）
B+0   SL 静态链
B+1   DL 动态链
B+2   RA 返回地址
B+3…  形参，然后局部变量（入口置零），然后临时量
```

**调用序列**（只用十条指令）：

```
INT 0,3            ; 占住新帧 SL/DL/RA（函数调用为 INT 0,4，多出的单元是返回值槽）
<实参 1> … <实参 k> ; 依次求值，正好落在新帧 B+3 …
INT 0,-(3+k)       ; 退回栈顶，值仍在内存里
CAL L,入口          ; L = 调用点所在层 − 被调过程名的声明层
```

被调过程入口 `INT 0,帧大小`；返回 `OPR 0,0`（令 `T := B−1`）。主程序 B=0，SL=DL=0，RA=−1。调用带返回值的函数而忽略结果时，同样要预留并回收返回值槽（PR #42）。

## §9 运行语义

[语言定义](language-spec.md) 约定严格、兼容、扩展三种 PL/0 模式及共用运行语义。默认运行严格模式。整数为 32 位补码，除法向零截断，除零是定位到源码的运行时错误。形参按值从左到右求值，局部变量每次进入过程置零，每个 write 表达式输出一行。

## §10 JSON 导出格式

[JSON 草案 v1](schema.md) 定义 `tokens`、`events`、`symtab`、`xref`、`quad`、`backpatch`、`prov` 的字段和跨视图编号。报告、LSP 和工作台以这些字段交换数据。

### 档位（草案）

`basic` 使用课程严格文法，关闭扩展，保留未优化的 `Module`，提供课程基础视图。`advanced` 允许启用扩展和优化，并提供全部讲解视图。档位与实际启用的扩展和优化选项由各模块对接。

| 角色 | `basic` | `advanced` |
|---|---|---|
| A | 严格文法，关闭扩展 | 允许扩展，扩展组合与引擎适用范围待定 |
| B | 自上而下生成未优化的 `Module`，提供 `events`、`symtab`、`xref`、`quad`、`backpatch`、`prov` 及三种课件 IR 视图，录制事件时提供 `parse_tree` 与 `ast`，两档可用 `explain <CODE>`；`quiz` 开放 8 种基础题型，`handcheck` 开放 `quad`、自顶向下 `backpatch`、`symtab`、`xref`、`frame`、`forms` 核对 | 共有视图不变，并行验证自底向上翻译，开放 `backpatch_bottom_up`、`reductions`，录制事件时另提供 `annotated_tree`、`attribute_graph` 和 `explain --at`；`quiz` 在开启事件录制后另开放 `attribute_value`、`attribute_dependency`、`explain_chain`，`handcheck` 另开放自底向上 `backpatch` 核对 |
| C | 关闭优化 | 允许优化，默认 pass 与工作台展示待定 |
| D | 接收未优化的 `Module`，按课程要求生成与运行 P-code | 允许接入优化产物，后端与运行开关待定 |

两档共用严格词法与主翻译路径。共有视图的值逐字节相同，`advanced` 增加上表中的专属视图。JSON 外层 `profile` 报告所选档位。

---

## 变更流程

定稿后修改契约（`include/pl0/`、`src/core/`、本文件、`error-codes.md`）：

1. 开 Issue，标签 `契约变更`，写明：改什么、为什么、影响谁；
2. 受影响的人在 Issue 中回复同意；
3. PR 同时修改头文件、本文件、`tests/unit/test_contracts.cpp`，四人中至少三人批准后合并；
4. 在下方变更记录中加一行。

## 签字

| 角色 | 成员 | 签字（在 PR 中批准即视为签字） | 日期 |
|---|---|---|---|
| A | 刘有康 | | |
| B | 钱梓恒 | | |
| C | 刘通良 | | |
| D | 金正扬 | | |

## 变更记录

| 日期 | 节 | 变更 | Issue/PR |
|---|---|---|---|
| | | 初稿 | |
| 2026-12-15 | §4, §6, §7, §8 | 同步 §6 `Call` 失效范围（含调用者形参与局部变量）、§7 溯源注册表与 explain 接口、§8 扩展四元式/返回值槽及 §4 解析引擎已接入状态 | Issue #46 |
