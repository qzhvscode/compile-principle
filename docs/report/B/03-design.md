# 第 3 章　系统总体设计

> 负责人：钱梓恒（B）。对应合规条目：**C05**、**C08**、**C13**、**C21**、**C24**。
> 本章引用的系统总体架构图与端到端运行流程图均由 `tools/report/figures.py` 自动生成；因横向信息密度较高，纸质排版建议采用**横向页面**（详见 [../figures/README.md](../figures/README.md)）。

## 3.1 总体架构与端到端运行流程

PL/0 Lens 以 **`include/pl0/*.hpp` 公共契约**为骨干，自上而下分为六层：多源语言前端层、核心契约与溯源总线、中端语义与中间表示层、优化与参考验证层、多目标后端执行层以及教学与开发体验工具层。

![PL/0 Lens 系统总体架构图](../figures/architecture.svg)

两条源语言管线（`compile_source` 处理 PL/0，`compile_cminus` 处理 C−）在共享的**未优化 `Module`（四元式 + 符号表）**处合龙：

- **`pl0 fmt`** 仅使用前端词法与递归下降，经事件树直接无损排版输出，不构建 `Module`、不经过优化器；
- **`pl0 explain`、`pl0 quiz`、`pl0 check` 与 `pl0 lsp`** 直接消费未优化 `Module` 与 `ProvRegistry`（其中 `pl0 explain` 即使在源码含错时也可查询诊断与已有语法/符号路径，并可在无错时经 `compile_module(..., ProvRegistry*)` 纳入 P-code 与运行步溯源；C− 目前仅支持 `explain`，`quiz`/`check`/`lsp` 面向 PL/0）；
- **错误门禁**（合规要求“有错不执行”）位于代码生成之前：若 `DiagSink` 中存在任何 `Error` 或 `Fatal`，则置 `executable = false` 终止后端生成与执行；
- **优化器与多目标后端**：无错放行后按 `-O0`（不优化）、`-O1`（`local`/`dce` 两趟）、`-O2`（`local`/`branch`/`licm`/`iv`/`dce` 五趟迭代至收敛）执行四元式优化（按函数粒度检查，含扩展四元式或带结果 `Call` 的函数整体跳过并记录 `RemarkKind::Missed`），最后送入 P-code/VM、WebAssembly 或 LLVM IR 后端。

![PL/0 Lens 端到端编译与运行流程图](../figures/runtime_flow.svg)

## 3.2 一趟扫描与统一规范事件流

合规条目 **C05** 要求“一趟扫描，以语法分析为核心，按需调用词法与代码生成”，同时课程又要求实现递归下降、LL(1)、SLR(1)、算符优先四种语法分析方法。为避免中端被四份独立语法树绑死，系统在 `include/pl0/event.hpp` 中定义了**规范事件流（`Event`）**：

- **`Token`**：语法匹配消费一个真实单词（含 `EOF`），携带源码区间与 `Token` 阶段 `ProvId`；
- **`Enter` / `Exit`**：进入/退出非终结符（`id` 为 `NontermId`，1–35），空产生式同样成对发出；
- **`Action`**：到达文法右部 `@name` 标记时立即触发（`id` 为 `ActionId`，1–26），驱动中端边解析边填符号表、边发射四元式；
- **`Error`**：语法诊断上报之后、恢复之前发出，通知中端进入中毒（仅语义检查）状态。

在 `examples/fact.pl0` 上实跑 `pl0 dump examples/fact.pl0 --what=events`，共产生 **380 条**规范事件，前 12 条原样输出节选如下（可见 `Enter`、`Token`、`Action` 交替推进，`@program_begin` 在 `demo` 单词之后立即触发）：

```json
{"seq":0,"kind":"Enter","id":1,"token":null,"range":{"file":0,"begin":{"line":1,"col":1,"offset":0},"end":{"line":1,"col":1,"offset":0}},"prov":0}
{"seq":1,"kind":"Token","id":0,"token":0,"range":{"file":0,"begin":{"line":1,"col":1,"offset":0},"end":{"line":1,"col":8,"offset":7}},"prov":1}
{"seq":2,"kind":"Token","id":0,"token":1,"range":{"file":0,"begin":{"line":1,"col":9,"offset":8},"end":{"line":1,"col":13,"offset":12}},"prov":2}
{"seq":3,"kind":"Action","id":1,"token":null,"range":{"file":0,"begin":{"line":1,"col":13,"offset":12},"end":{"line":1,"col":13,"offset":12}},"prov":0}
{"seq":4,"kind":"Token","id":0,"token":2,"range":{"file":0,"begin":{"line":1,"col":13,"offset":12},"end":{"line":1,"col":14,"offset":13}},"prov":5}
{"seq":5,"kind":"Enter","id":2,"token":null,"range":{"file":0,"begin":{"line":2,"col":1,"offset":14},"end":{"line":2,"col":1,"offset":14}},"prov":0}
{"seq":6,"kind":"Enter","id":3,"token":null,"range":{"file":0,"begin":{"line":2,"col":1,"offset":14},"end":{"line":2,"col":1,"offset":14}},"prov":0}
{"seq":7,"kind":"Token","id":0,"token":3,"range":{"file":0,"begin":{"line":2,"col":1,"offset":14},"end":{"line":2,"col":6,"offset":19}},"prov":6}
{"seq":8,"kind":"Enter","id":4,"token":null,"range":{"file":0,"begin":{"line":2,"col":7,"offset":20},"end":{"line":2,"col":7,"offset":20}},"prov":0}
{"seq":9,"kind":"Token","id":0,"token":4,"range":{"file":0,"begin":{"line":2,"col":7,"offset":20},"end":{"line":2,"col":10,"offset":23}},"prov":7}
{"seq":10,"kind":"Token","id":0,"token":5,"range":{"file":0,"begin":{"line":2,"col":11,"offset":24},"end":{"line":2,"col":13,"offset":26}},"prov":8}
{"seq":11,"kind":"Token","id":0,"token":6,"range":{"file":0,"begin":{"line":2,"col":14,"offset":27},"end":{"line":2,"col":16,"offset":29}},"prov":9}
```

## 3.3 核心模块边界与接口契约

四位成员通过 [docs/contracts.md](../../contracts.md) 与 `include/pl0/*.hpp` 零循环依赖对接，各层边界清晰：

| 层次与目录 | 负责人 | 核心公共接口 / 数据类型 | 职责与依赖边界 |
|---|---|---|---|
| 公共契约 `include/pl0/` | 全组 | `SourceRange`、`Token`、`DiagSink`、`EventSink`、`ParserEngine`、`Symbol`、`Module`/`Quad`、`ProvId`、`Instr` | 仅声明纯数据结构与抽象接口，编号由 `test_contracts.cpp` 锁定 |
| 前端 `src/lex`、`src/grammar`、`src/parse`、`src/fuzz`、`src/format`、`src/lsp`、`src/incremental` | A（后由 B 接手推进） | `Lexer`、`DfaLexer`、`Grammar`、`RecursiveDescentParser`/`LL1Parser`/`SLRParser`/`OPGParser`、`build_railroad_collection` | 实现 `TokenStream` 与 `ParserEngine`，向 `EventSink` 发规范事件、向 `DiagSink` 报 `E1xxx`/`E2xxx` 诊断 |
| 中端与教学 `src/sema`、`src/ir`、`src/explain`、`src/pipeline`、`src/quiz` | B | `SymbolTable`、`QuadBuilder`、`Translator`、`BottomUpTranslator`、`ProvRegistry`、`ExplainIndex`、`compile_source`、`compile_cminus` | 消费事件流产出未优化 `Module`、多形式 IR、分析树/AST/属性图、讲解报告、自测题与手算核对结果；不反向依赖优化器或 VM |
| 第二语言 `src/cminus/` | A 前端 + B 语义/翻译 | `cminus::CMinusLexer`、`cminus::CMinusParser`、`cminus::CMinusTranslator` | 独立词法/语法发 `CmNontermId`/`CmActionId`（1001 起）事件，B 侧直接产出共享扩展 `Module` |
| 优化与验证 `src/opt/`、`oracle/` | C | `opt::optimize(Module&, int level, std::vector<Remark>* = nullptr)`、`oracle/pl0ref` | 在原地修改同构 `Module`（见 `include/pl0/opt.hpp`）；含扩展四元式的函数保守跳过；`oracle/pl0ref` 独立解释源码执行三方差分 |
| 后端与驱动 `src/backend`、`src/vm`、`src/wasm`、`src/llvm`、`src/driver`、`dap/` | D | `backend::compile_module(Module, ..., ProvRegistry*)`、`pl0::backend::VM`（经 `step()` 等方法驱动）、`backend::emit_target`（`src/backend/targets.hpp`，内部调用 `backend::target::emit_wasm` 与 `emit_llvm`） | 消费 `Module` 生成 P-code/Wasm/LLVM IR 并运行/调试；驱动层负责 CLI 路由与多目标切换 |

## 3.4 全局溯源 DAG（`ProvRegistry`）架构设计

为实现“从任意源码行列一键追到四元式、回填记录、P-code 指令与运行步”（独创点②），`src/explain/prov_registry.cpp` 维护编译期只增不减的有向无环图（DAG）：

1. **连续登记与无环不变量**：调用 `ProvRegistry::add(stage, range, parents)` 按 1 起连续分配 `ProvId`（0 表示未登记），校验所有父节点编号均已存在并对父节点列表按首次出现顺序去重，从构造上保证 DAG 无环；
2. **实际登记的 6 阶段链**：当前主干源码真实登记的阶段链为 **`Token → Parse → Symbol → Quad → PCode → Run`**（`Stage` 枚举中预留的 `Source` 与 `Opt` 尚未在管线中登记，故架构图与本章如实按 6 阶段表述）；
3. **广度优先源码回溯**：`source_of(id)` 优先返回节点自身携带的 `SourceRange`，否则按父节点顺序执行 BFS 找到最近的源码区间；后端 `compile_module` 接收可选 `ProvRegistry*` 以四元式 `prov` 为父登记 `PCode` 节点，运行历史再以 `PCode` 为父关联 `Run` 节点；
4. **索引化按位置查询（`ExplainIndex`）**：`src/explain/query.cpp` 将词法、语法路径、AST 路径、符号绑定、直接/语句级关联四元式、回填序号及下游 `PCode`/`Run` 明细（直接传入的同阶段同编号明细优先于注册表自动占位）统一组装为 `ExplainReport`，同时供 `pl0 explain --at` 与 `pl0 lsp` 悬停复用。

在 `examples/fact.pl0` 第 6 行第 5 列（`if` 关键字）实跑 `pl0 explain examples/fact.pl0 --at 6:5 --input=3` 的原样逐字输出如下（可见递归 3 层活动记录基址 `B=5/9/13`、参数 `k` 位于 `addr=8/12/16`；完整四元式与回填联动细节见第 7 章）：

```text
位置与单词
6:5 token 18
语法路径
Prog 1:1-13:1
Block 2:1-12:4
ProcOpt 4:1-8:6
ProcItem 4:1-8:6
Block 5:3-8:6
Body 5:3-8:6
Statement 6:5-7:48
AST 路径
48
47
31
30
29
28
符号与引用
四元式与回填
s4 #1 (JLe, s5, 1, 3) statement 回填 0 2
s4 #2 (Jmp, -, -, 5) statement 回填 1 4
s4 #3 (Assign, 1, -, s3) statement
s4 #4 (Jmp, -, -, 10) statement 回填 3 5
s4 #5 (Sub, s5, 1, t0) statement
s4 #6 (Param, t0, -, -) statement
s4 #7 (Call, s4, 1, -) statement
s4 #8 (Mul, s3, s5, t1) statement
s4 #9 (Assign, t1, -, s3) statement
P-code 与运行
pcode 158 PC=2 LOD 0,3 行 6
pcode 159 PC=3 LIT 0,1 行 6
pcode 160 PC=4 OPR 0,13 行 6
pcode 161 PC=5 JPC 0,9 行 6
pcode 162 PC=6 LIT 0,1 行 6
pcode 163 PC=7 STO 1,4 行 6
pcode 164 PC=8 JMP 0,19 行 7
pcode 165 PC=9 INT 0,3 行 7
pcode 166 PC=10 LOD 0,3 行 7
pcode 167 PC=11 LIT 0,1 行 7
pcode 168 PC=12 OPR 0,3 行 7
pcode 169 PC=13 INT 0,-4 行 7
pcode 170 PC=14 CAL 1,1 行 7
pcode 171 PC=15 LOD 1,4 行 7
pcode 172 PC=16 LOD 0,3 行 7
pcode 173 PC=17 OPR 0,4 行 7
pcode 174 PC=18 STO 1,4 行 7
run 191 step=13 PC=2 LOD 0,3 B=5 addr=8 行 6
run 192 step=14 PC=3 LIT 0,1 B=5 行 6
run 193 step=15 PC=4 OPR 0,13 B=5 行 6
run 194 step=16 PC=5 JPC 0,9 B=5 行 6
run 195 step=17 PC=9 INT 0,3 B=5 行 7
run 196 step=18 PC=10 LOD 0,3 B=5 addr=8 行 7
run 197 step=19 PC=11 LIT 0,1 B=5 行 7
run 198 step=20 PC=12 OPR 0,3 B=5 行 7
run 199 step=21 PC=13 INT 0,-4 B=5 行 7
run 200 step=22 PC=14 CAL 1,1 B=5 行 7
run 201 step=24 PC=2 LOD 0,3 B=9 addr=12 行 6
run 202 step=25 PC=3 LIT 0,1 B=9 行 6
run 203 step=26 PC=4 OPR 0,13 B=9 行 6
run 204 step=27 PC=5 JPC 0,9 B=9 行 6
run 205 step=28 PC=9 INT 0,3 B=9 行 7
run 206 step=29 PC=10 LOD 0,3 B=9 addr=12 行 7
run 207 step=30 PC=11 LIT 0,1 B=9 行 7
run 208 step=31 PC=12 OPR 0,3 B=9 行 7
run 209 step=32 PC=13 INT 0,-4 B=9 行 7
run 210 step=33 PC=14 CAL 1,1 B=9 行 7
run 211 step=35 PC=2 LOD 0,3 B=13 addr=16 行 6
run 212 step=36 PC=3 LIT 0,1 B=13 行 6
run 213 step=37 PC=4 OPR 0,13 B=13 行 6
run 214 step=38 PC=5 JPC 0,9 B=13 行 6
run 215 step=39 PC=6 LIT 0,1 B=13 行 6
run 216 step=40 PC=7 STO 1,4 B=13 addr=4 行 6
run 217 step=41 PC=8 JMP 0,19 B=13 行 7
run 218 step=43 PC=15 LOD 1,4 B=9 addr=4 行 7
run 219 step=44 PC=16 LOD 0,3 B=9 addr=12 行 7
run 220 step=45 PC=17 OPR 0,4 B=9 行 7
run 221 step=46 PC=18 STO 1,4 B=9 addr=4 行 7
run 222 step=48 PC=15 LOD 1,4 B=5 addr=4 行 7
run 223 step=49 PC=16 LOD 0,3 B=5 addr=8 行 7
run 224 step=50 PC=17 OPR 0,4 B=5 行 7
run 225 step=51 PC=18 STO 1,4 B=5 addr=4 行 7
诊断
说明
```

## 3.5 双档位控制与 PL/0 / C− 合龙架构

`src/pipeline/pipeline.cpp` 通过 `CompileOptions{profile, record_events, validate_events}` 统一控制单次编译管线：

- **`Profile::Basic`**：仅挂载自顶向下 `ir::Translator`，按需串联 `EventRecorder` 与 `EventValidator`；
- **`Profile::Advanced`**：额外实例化 `ir::BottomUpTranslator` 与 `explain::AttributeGraph`，经 `TeeEventSink` 把同一份事件流并行送入两条翻译路径；解析结束后自动调用 `record_ir_comparison` 做逐条四元式语义对拍（记录 `bottom_up_equal`）并调用 `validate_attribute_alignment` 校验属性节点归属合法性；
- **多前端共享后端**：`compile_cminus`（`src/pipeline/cminus.cpp`）使用独立 C− 词法/语法（`cminus::CMinusLexer`、`cminus::CMinusParser`）与 `cminus::CMinusTranslator`，最终返回同样的 `CompileResult`（含 `Module` 与 `ProvRegistry`），使 D 侧 `compile_module`、栈式 VM、Wasm 与 LLVM 后端无需关心源语言即可直接生成目标代码并执行。

## 可复现命令

```sh
pl0 dump examples/fact.pl0 --what=events
pl0 explain examples/fact.pl0 --at 6:5 --input=3
pl0 dump examples/fact.pl0 --profile=advanced --what=bottom_up_equal
```
