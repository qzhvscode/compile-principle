# 语义分析与符号表

- **负责人** B（钱梓恒）
- **首次交付** M1
- **方案出处** 实现方案 §6.1–§6.3，课件第 7 章 S34–S35、第 8 章 S17

## 调用顺序

`SymbolTable` 是一次编译的语义 API。调用方持有 `NameTable` 和 `DiagSink`。后续 `Translator` 按规范事件调用本模块，并负责翻译动作与四元式发射。

| API | 对应动作和结果 |
|---|---|
| `begin_program(name, range, prov)` | ProgramBegin 建立 s0，并进入第 0 层作用域。程序名只保留在合成符号中 |
| `declare_const`、`declare_var` | DeclareConst、DeclareVar 登记声明，变量分配帧槽，常量保留数值 |
| `begin_proc`、`declare_param` | ProcBegin 先登记父层过程名再压栈。DeclareParam 按声明顺序分配形参槽，须先于该块的局部变量 |
| `block_ready()` | BlockReady 封存当前作用域的帧大小，即 3 + 形参数 + 局部变量数，并返回该值 |
| `resolve(name, use, range, prov)` | LoadName 使用 Read，Assign 和 Read 动作使用 Write。有类型冲突或未声明时返回含 kNoSym 的 Resolution |
| `resolve_call(name, argc, range, prov)` | Call 动作同时校验目标类型和实参数量，成功返回 SymId 与层差。通用 resolve 的 Call 用途只检查目标种类，严格模式实调用用 resolve_call |
| `end_proc()`、`end_program()` | ProcEnd、ProgramEnd 在弹出查找表前检查本层用户声明的使用情况，归档项继续可查询 |
| `symbol(id)`、`symbols()`、`xref()` | 单项查找、可赋给 Module::symbols 的归档快照、按 schema 字段组织的 xref 快照。后续声明可能使单项引用失效 |

声明、引用的位置均使用名称所在范围，溯源编号可由调用方传入，默认是 0。严重级别和编号沿用既有诊断契约。失败绑定、用途错误和实参数量错误不计入 xref 或 Usage。若上游用 kNoName 表示缺失名字，本模块直接返回失败标记。重复过程头仍需与 end_proc 配对，恢复层的声明和引用不登记，退出后恢复父层。

## 作用域、诊断与归档

- 主程序合成符号的声明层为 −1，体层为 0。每个有效作用域的编号使用其过程 SymId。同一作用域的形参与局部变量重名报 E3002，平级过程各自维护局部表。引用层差为当前体层减声明层。
- 名称查找自内向外逐层哈希查找，预期开销随嵌套层数增长。xref 按 SymId 输出所有用户声明，含零引用项。各组按文件编号和字节偏移排序，同位置保留登记次序。
- 过程形参会遮蔽外层可见的同名符号，包括父作用域刚登记的过程自身，均给 E3009 Note 并附前次声明位置。此后同名调用绑定到形参，报 E3004。
- 成功自调用计为一次调用，符合 S08 对 `calls == 0` 的判定。过程的使用在声明它的作用域退出时检查，因此会计入后续兄弟过程和父作用域中的调用。
- E3001 拼写建议只考虑当前可见声明，按 Levenshtein 距离（最多 2）、作用域远近、字典序选择。调用目标未绑定时不继续执行类型或实参数量检查。
- T3 校验严格模式的值参数数量。引用参数检查随引用扩展实现，E3007 由下一棒的表达式生成实现。本目录提供内存中的 xref 快照，命令行 JSON 接入在后续阶段。

`tests/unit/test_sema.cpp` 以手写动作顺序复现嵌套调用与阶乘的声明、层差和引用记录。八个端到端诊断用例保留 todo。当前用例驱动只对失败运行校验 `diags`，E3008/E3009 的用例保留成功运行预期，诊断级别和位置由单测核验。
