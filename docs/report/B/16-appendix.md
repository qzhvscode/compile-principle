# 第 16 章　附录

> 负责人：全组（钱梓恒统稿）。对应课程设计报告模板条目：「系统主要函数说明（主要功能、输入、输出、实现思想）」「系统代码（必须有注释）」及大纲合规条目 **C24**、**C25**。
> 本章主要函数说明表由 `tools/report/check_functions.py` 自动与源码定义逐条核验；关键代码片段按「文件 + 函数名」从源码原样提取；测试用例汇总表由脚本扫描 `tests/cases/**/meta.json` 统计生成。

---

## 16.1 跨平台构建、测试与运行指南

### 16.1.1 环境依赖

- **必需**：CMake ≥ 3.20、支持 C++20 的编译器（GCC ≥ 11 / Clang ≥ 14 / MSVC 2022）、Python ≥ 3.8（用于运行测试驱动器与本地编译工作台）。
- **可选**：Node.js ≥ 18（运行 WebAssembly 目标测试、DAP 协议测试与工作台 JS 虚拟机对拍）、Clang ≥ 17（编译运行 `--target=llvm` 输出的 `.ll` 文件）、Flex + Bison（启用 `-DPL0_FLEX_BISON=ON` 运行对照前端）、Inkscape 与 Python `python-docx`/`markdown-it-py`（生成 Word 报告）。

### 16.1.2 Windows 构建与运行

1. **Visual Studio 2022（MSVC）**：
   ```powershell
   cmake --preset msvc
   cmake --build --preset msvc
   ctest --preset msvc --output-on-failure
   ```
   产物位于 `build/msvc/bin/Debug/pl0.exe`。
2. **MSYS2 UCRT64（MinGW g++）**：请在 UCRT64 终端中执行（勿混用 MSYS `/usr/bin/cmake` 与不匹配的运行库）：
   ```sh
   pacman -S mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
   cmake --build build --parallel
   ctest --test-dir build --output-on-failure
   ```
3. **免环境 Windows 发布包与课堂演示**：
   ```powershell
   cmake -S . -B build/package -DCMAKE_BUILD_TYPE=Release -DPL0_BUILD_TESTS=OFF -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
   cmake --build build/package --config Release --parallel
   python tools/backend/package_release.py build/package/bin/Release/pl0.exe build/pl0-backend.zip
   ```
   解压后双击 `self-check.cmd`（3 项快速验收）或 `DEMO.cmd`（6 项课堂演示菜单，前 5 项不依赖 Python/Node/VS Code）。

### 16.1.3 Linux / macOS 构建与运行

```sh
# 1. Debug 构建与全量测试
cmake --preset debug -DPL0_WERROR=ON
cmake --build --preset debug --parallel
ctest --preset debug --output-on-failure

# 2. Linux AddressSanitizer + UBSan 构建
cmake --preset asan
cmake --build --preset asan --parallel
ctest --preset asan --output-on-failure

# 3. Linux Flex + Bison 对照前端（可选）
cmake -S . -B build-flexbison -DCMAKE_BUILD_TYPE=Debug -DPL0_FLEX_BISON=ON
cmake --build build-flexbison --parallel --target pl0 pl0_flexbison
ctest --test-dir build-flexbison -L flexbison --output-on-failure
```

> **平台构建口径说明**：GitHub Actions CI 覆盖 Linux（GCC / Clang+ASan / Flex+Bison）与 Windows（MSVC / MinGW g++）；macOS 平台（Apple Clang 17）由 D 侧在主干代码基础上另加独立的 LSP 浮点解析补丁（该补丁不在主干）后完成构建与全量复测，详见 [../D/13-test.md](../D/13-test.md)。

### 16.1.4 常用运行与双形态编译工作台构建启动说明

```sh
# 1. 运行 PL/0 与 C− 示例
build/debug/bin/pl0 run examples/fact.pl0 --input=5
build/debug/bin/pl0 run tests/cases/cminus/gcd/prog.cm --input=48,18

# 2. 构建纯浏览器离线单文件编译工作台（需要 Node.js >= 20 与 Emscripten 7.0.5）
cd web && npm ci && npx tsc --noEmit
cd .. && node web/build.mjs --emsdk <emsdk目录>
# 生成单文件：web/dist/pl0-workbench.html（约 6.8 MB，可拷贝至任意路径双击 file:// 离线打开）

# 3. 本地 HTTP 备用版编译工作台（无需 Node/Emscripten，仅依赖 Python 标准库与已编好的 pl0）
python3 web/server.py --pl0 build/debug/bin/pl0

# 4. D 侧浏览器离线回放面板（双击打开即可载入 trace.json）
# 文件位置：dap/panel/index.html
```

---

## 16.2 系统主要函数说明表

下表精选 **52 个核心函数**，均匀覆盖 A（前端 13 个）、B（中端与教学 13 个）、C（优化与验证 13 个）、D（后端与驱动 13 个）四个模块，满足课程设计模板「主要功能、输入、输出、实现思想」要求，并由 `tools/report/check_functions.py` 逐一核验源码真实定义。

### 16.2.1 A 侧：前端、文法、格式化、LSP 与增量模块（13 个）

| 函数名 | 所属文件 | 主要功能 | 输入 | 输出 | 实现思想 |
|---|---|---|---|---|---|
| `Lexer::next` | `src/lex/lexer.cpp` | 按需扫描下一个严格 PL/0 单词 | 当前字符游标、源码缓冲区、名字表、诊断槽 | 下一个 `Token`（或 `Eof`） | 手写 19 态 DFA，跳过空白后按首字节分流，用 1 字节超前实现最长匹配，遇非法字符或孤立 `:` 报诊断并就地恢复 |
| `NameTable::intern` | `src/lex/name_table.cpp` | 标识符字符串驻留 | 标识符 `std::string_view` | 唯一 `NameId`（0 起递增） | 使用 `std::deque<std::string>` 保证地址稳定，配合 `unordered_map<string_view, NameId>` 实现均摊 O(1) 零拷贝驻留 |
| `compile_regex` | `src/lex/regex.cpp` | 将正规式编译为 Thompson NFA | 正规式字符串与接受类别 | `Nfa` 状态机 | 递归下降解析并/连接/闭包与字符类，按 Thompson 构造法则组装 ε-NFA |
| `DfaLexer::next` | `src/lex/dfa_lexer.cpp` | 基于最小 DFA 转移表扫描单词 | 当前输入位置与最小 DFA 表 | `Token` 序列 | 按最大咀嚼原则沿转移表推进，记录最近接受态并回退至最长匹配，用于与手写词法器差分对拍 |
| `LL1Table::build` | `src/grammar/ll1.cpp` | 构造 LL(1) 预测分析表与冲突清单 | `Grammar` 对象 | `LL1Table`（含 FIRST/FOLLOW/SELECT 与冲突） | 不动点迭代计算可空集、FIRST 与 FOLLOW，按 SELECT 填入 `M[A, a]` 并检出悬空 `else` 唯一冲突 |
| `OpgTable::build` | `src/grammar/opg.cpp` | 构造表达式算符优先关系表 | 内嵌无 ε 表达式子文法 | `OpgTable`（`⋖`/`≐`/`⋗` 矩阵） | 不动点迭代仅扫右部前两个/后两个符号求 FIRSTVT/LASTVT，再按相邻符号规则填表 |
| `build_railroad_collection` | `src/grammar/railroad.cpp` | 从内嵌严格文法自动生成 EBNF 铁路图 | `Grammar` 对象 | 35 张非终结符 SVG 与合并总览数据 | 将右递归 `*Tail`/`*Opt` 产生式折叠回 EBNF 重复环与可选旁路，计算紧凑布局并渲染黑白打印友好 SVG |
| `RecursiveDescentParser::parse` | `src/parse/recursive_descent.cpp` | 递归下降语法分析并产出规范事件流 | `TokenStream`、`EventSink`、`DiagSink` | 规范事件流与语法诊断 | 35 个非终结符按预测分支推进，`StatementTail` 改显式迭代消除深递归栈溢出，出错时按 `FOLLOW` 同步恢复 |
| `LL1Parser::parse` | `src/parse/ll1_parser.cpp` | 表驱动 LL(1) 语法分析 | `TokenStream`、`EventSink`、`DiagSink` | 与 `rd` 逐条一致的事件流 | 维护显式文法符号/退出标记栈查表展开，悬空 `else` 移进优先，错误时逆序闭合受损框架 |
| `SLRParser::parse` | `src/parse/slr_parser.cpp` | SLR(1) 自底向上语法分析 | `TokenStream`、`EventSink`、`DiagSink` | 建树重放后的规范事件流 | 驱动 LR(0) 项目集 `ACTION`/`GOTO` 表移进归约建树，随后按规范先序重放事件，遇错沿状态栈恐慌恢复 |
| `suggest_repairs` | `src/parse/repair.cpp` | 生成代价最小语法修复建议 | 含错源码与搜索上限参数 | 按「剩余错误 → 代价 → 前进词数」排序的建议 | 在首错邻域做有界插/替/删搜索（插 1/替 2/删 3），自动空格保护并用递归下降实测复验每个候选 |
| `format_pl0` | `src/format/fmt.cpp` | 无损格式化 PL/0 源码 | 原始 PL/0 源码字符串 | 规范化源码或空（有错时） | 用递归下降构建事件树，按 `SignOpt` 与二元规则区分空格，保留最多 1 个空行确保幂等且语义等价 |
| `IncrementalDocument::try_incremental_syntax` | `src/incremental/reparse.cpp` | 语句级局部语法重分析与事件拼接 | 增量词法映射与旧事件树 | 是否局部成功并更新事件流 | 寻找覆盖变更词且首尾未动的最小 `Statement`/`Body`/`Block` 节点，带 1 词超前调 `parse_rule` 重分析后重映射锚点 |

### 16.2.2 B 侧：语义分析、中间代码、溯源、C− 翻译与自测模块（13 个）

| 函数名 | 所属文件 | 主要功能 | 输入 | 输出 | 实现思想 |
|---|---|---|---|---|---|
| `SymbolTable::declare` | `src/sema/symbol_table.cpp` | 在当前作用域声明符号并分配帧偏移 | 名字、种类、源码区间与溯源号 | `SymId` | 在活跃作用域栈顶哈希表 O(1) 判重（`E3002`），外层扫描报遮蔽（`E3009`），同时写入永久归档表 `archive_` |
| `SymbolTable::resolve` | `src/sema/symbol_table.cpp` | 词法作用域链查表并计算层差 | 名字、引用用途、区间与溯源号 | `Resolution`（符号、层差或失败绑定） | 自栈顶向栈底逐层查找并记录 `level_diff` 与 `xref` 引用，未命中时用编辑距离给拼写建议并报 `E3001` |
| `QuadBuilder::backpatch` | `src/ir/quad_builder.cpp` | 拉链回填跳转目标并记录回填账本 | 待填链表 `PatchList`、目标下标与溯源号 | 更新四元式目标并追加 `PatchEntry` | 先校验全链均为未填跳转与合法目标，再原子登记修改前后快照并统一改写 `res`，保证失败不留半状态 |
| `Translator::finish` | `src/ir/translator.cpp` | 结束自顶向下事件翻译并封装 `Module` | 翻译器累积符号表与四元式构建器 | `std::optional<Module>` | 核对事件栈闭合，若处于错误中毒状态或存在 Error 诊断则返回空以阻断后端执行，否则归档规范 `Module` |
| `same_ir` | `src/ir/bottom_up.cpp` | 对拍自顶向下与自底向上翻译产物 | 两份 `Module`（常规与归约路径） | 是否语义逐条等价（`bool`） | 委托 `first_ir_difference` 逐符号、逐帧宽、逐四元式（忽略 `prov`）严格比对，验证 `bottom_up_equal` |
| `to_indirect` | `src/ir/forms.cpp` | 将基础四元式转换为间接三元式 | 未优化 `Module` | 间接三元式表、执行序 `order` 与 `origins` | 基本块内按表达式值编号复用无副作用三元式，遇 `Call` 或变量写失效依赖项，并记录 `origins` 供无损还原 |
| `ProvRegistry::source_of` | `src/explain/prov_registry.cpp` | 沿溯源 DAG 广度优先回溯源码区间 | 任意阶段 `ProvId` | 最近的 `std::optional<SourceRange>` | 优先返回节点自身区间，否则按父边登记顺序执行 BFS 查找到首个携带源码区间的祖先，保证确定性 |
| `build_ast` | `src/explain/syntax_tree.cpp` | 从具体分析树提炼抽象语法树（AST） | 具体分析树、源码与符号表 | AST 节点数组 | 折叠文法右递归尾节点与冗余标点，将符号绑定 `SymId` 与运算符直接挂载到语义节点 |
| `AttributeGraph::connect` | `src/explain/attribute_graph.cpp` | 登记属性依赖边并强制无环拓扑序 | 源属性号、目标属性号、规则名与回填信息 | 追加属性依赖边 | 构造期断言 `from < to && to < attributes_.size()`，从数据结构层面禁止属性图出现环路 |
| `ExplainIndex::explain_at` | `src/explain/query.cpp` | 按源码行列聚合全链路 6 阶段溯源报告 | 源码行列位置与下游 P-code/Run 映射 | `ExplainReport` | 通过预建区间与溯源索引一次性关联词法、语法路径、AST、符号层差、直接/语句四元式、P-code 及运行步 |
| `compile_source` | `src/pipeline/pipeline.cpp` | PL/0 统一单遍编译管线入口 | 源码、解析引擎、档位与选项 | `CompileResult` | 按 `basic`/`advanced` 挂载自顶向下翻译器或 `TeeEventSink` 双路对拍，并执行 `validate_attribute_alignment` 校验 |
| `CMinusTranslator::materialize_top_if_needed` | `src/cminus/translator.cpp` | C− 左值表达式延迟物化为右值 | 操作数栈顶延迟位置描述 `PlaceKind` | 发射 `LoadIdx`/`LoadInd` 并转为右值 | 解决 `Expression -> SimpleExpression AssignTail` 零回溯歧义：确认非赋值左值后才按需读取数组/指针值 |
| `generate_quiz` | `src/quiz/quiz.cpp` | 基于真实编译结果生成确定性答辩题 | `CompileResult` 与 `QuizOptions` | `Quiz`（题面、标准答案与证据） | 使用 `SplitMix64` 从当前程序真实符号/四元式/回填/属性图抽取候选并生成 11 种题型与结构化证据 |

### 16.2.3 C 侧：代码优化、参考解释器与编译工作台模块（13 个）

| 函数名 | 所属文件 | 主要功能 | 输入 | 输出 | 实现思想 |
|---|---|---|---|---|---|
| `build_flow_graph` | `src/opt/cfg.cpp` | 划分基本块并构造过程控制流图 CFG | 单个 `Function` 四元式序列 | `FlowGraph`（基本块与前驱/后继边） | 按首条、跳转目标、跳转下条三条规则找入口语句分块，按块尾跳转指令建立控制流有向边 |
| `Dag::make` | `src/opt/dag.cpp` | 基本块内 DAG 公共子表达式查找与建点 | 运算符、左右子结点编号 | 已有或新建 DAG 结点号 | 查找已有同运算符同子结点（交换律归一化）结点以消除公共子表达式，否则新建结点 |
| `run_local` | `src/opt/local.cpp` | 基本块内 DAG 局部优化与常量/复写传播 | `Module`、单函数与备注列表 | 是否发生改动及备注 | 边建 DAG 边就地改写四元式（不重排有副作用指令），实现常量折叠、代数化简、公共子表达式复用，`call` 后失效全部变量 |
| `live_variables` | `src/opt/liveness.cpp` | 反向数据流迭代求解各基本块活跃变量 | `Module`、函数与 `FlowGraph` | 各块 `in`/`out` 活跃变量集 | 计算块级 `use`/`def` 后迭代 `in = use ∪ (out - def)` 至不动点，保守将 `call` 视为引用全部变量、`ret` 引用外层变量 |
| `run_dce` | `src/opt/cleanup.cpp` | 死代码与不可达基本块清理 | `Module`、函数与备注列表 | 压缩后四元式序列与重映射目标 | 先删从入口不可达块，再按活跃变量删去无用赋值，最后重映射全函数所有跳转下标 |
| `run_branch` | `src/opt/cleanup.cpp` | 常量条件跳转化简与冗余跳转消除 | `Module`、函数与备注列表 | 化简后的控制流四元式 | 编译期求值常数比较：恒真改无条件跳转、恒假直接删除，并删去跳向紧邻下条的无效 `Jmp` |
| `dominators` | `src/opt/loops.cpp` | 迭代计算控制流图必经结点集合 `D(n)` | `FlowGraph` | 必经关系二维布尔矩阵 | 入口仅含自身、其余可达块取全集，反复与全部可达前驱交集并入自身直至不动点 |
| `natural_loops` | `src/opt/loops.cpp` | 识别回边并构造全部自然循环 | `FlowGraph` 与必经矩阵 | 按块数升序排列的 `Loop` 列表 | 找满足 `d dom n` 的回边 `n -> d`，反向搜索不经 `d` 可达 `n` 的点集并合并同入口循环，保证内层优先 |
| `run_licm` | `src/opt/licm.cpp` | 循环不变运算检测与安全外提 | `Module`、函数与备注列表 | 创建前置块并外提符合条件四元式 | 结合到达定值找不变运算，逐条校验课件条件①(i)-(iii)与条件②，拒绝可能除零外提并记录详细备注 |
| `run_iv` | `src/opt/ivopt.cpp` | 强度削弱与 32 位不溢出归纳变量删除 | `Module`、函数与备注列表 | 递推加法替代乘法与改写循环条件 | 识别基本与同族归纳变量 `c1*I+c2`，削弱乘法为加法；仅在精确证明 32 位补码不溢出（或奇数等值比较）时删原变量 |
| `optimize` | `src/opt/pass_manager.cpp` | 优化器总控与函数粒度扩展保护 | `Module&`、优化级别 `0/1/2` 与备注槽 | `Stats`（前后四元式数与备注） | 函数粒度检测扩展四元式或带结果 `Call` 命中即跳过；`-O1` 跑 `local/dce`，`-O2` 五趟迭代至收敛（上限 8 轮） |
| `run` | `oracle/pl0ref/interpreter.py` | Python 独立参考解释器主执行入口 | 语法树根节点与输入整数流 | 输出列表、读入数与异常诊断 | 直接遍历 AST 按 32 位补码回绕、向零截断除法与静态链层差求值，零共享 C++ 代码作三方差分标准答案 |
| `newMachine` | `web/js/vm.js` | 工作台浏览器端 JS P-code 解释器构造 | P-code 指令表、符号元数据与输入 | 可单步/回放快照的虚拟机实例 | 严格对照 `src/vm/vm.cpp` 语义逐条执行并缓存受总量上限保护的栈快照，支持前端运行栈与活动链可视化 |

### 16.2.4 D 侧：代码生成、虚拟机、多目标与驱动模块（13 个）

| 函数名 | 所属文件 | 主要功能 | 输入 | 输出 | 实现思想 |
|---|---|---|---|---|---|
| `compile_module` | `src/backend/module.cpp` | 将共享 `Module` 编译为 P-code 目标程序 | `Module`、后端选项与可选 `ProvRegistry*` | `Program`（指令序列、过程表与源码映射） | 为每个过程建立槽位与临时量映射，按层差发射大纲 10 指令及 `LDA`/`LDI`/`STI`/`BND` 扩展指令，并登记 `PCode` 溯源 |
| `compile_ir` | `src/backend/backend.cpp` | 将文本 `.ir` 中间代码编译为 P-code | 文本四元式 `IRProgram` 与窥孔级别 | `Program` | 扫描 `.ir` 过程与变量布局生成栈式机代码，`-O1/-O2` 附加跳转链折叠与死指令窥孔优化 |
| `check_program` | `src/backend/backend.cpp` | 校验 P-code 目标程序结构合法性 | `Program` | 合法返回或抛出结构异常 | 验证操作码、子码、跳转目标范围及过程入口元数据，防止损坏目标文件送入 VM 或多目标后端 |
| `VM::base` | `src/vm/vm.cpp` | 按静态链或 Display 定位外层活动记录基址 | 层差 `levels` | 目标帧基址 `addr` | 静态链模式沿 `STACK[b]` 跳 `levels` 次并累计 `linkHops`；Display 模式 O(1) 直接查 `display[level - levels]` |
| `VM::step` | `src/vm/vm.cpp` | 执行单条 P-code 指令并记录增量日志 | 可选访问地址输出指针 | 更新寄存器/栈/输出并写 `Delta` | 取 `CODE[p]` 分派执行十条指令与扩展访存，调试模式记录改写前单元格快照并每 256 步生成检查点 |
| `VM::back` | `src/vm/vm.cpp` | 假想栈式机单步回退（可逆调试核心） | 当前调试历史 `log` | 是否成功回退一步 | 弹出末尾 `Delta` 逆序还原被修改栈单元、寄存器、活动帧、Display 与输入输出游标 |
| `VM::seek` | `src/vm/vm.cpp` | 快速定位至任意历史执行步号 | 目标步号 `n` | 恢复虚拟机到第 `n` 步状态 | 从不晚于 `n` 的最近周期检查点恢复状态，再向前重放至第 `n` 步，兼顾长轨迹跳转速度与内存 |
| `VM::edit` | `src/vm/vm.cpp` | 调试态在线改写活动变量并分叉重算 | 绝对栈地址 `addr` 与新整数值 | 修改栈值并截断后续历史 | 禁止改写任意活动帧 `SL/DL/RA` 连接单元，写入新值后截断当前步之后的旧历史以便重放分叉路径 |
| `layout` | `src/backend/targets.cpp` | 多目标过程划分与 λ 提升捕获闭包求解 | `Program` 与 `lifted` 标志 | 目标中间 `Module`（含捕获变量表） | 划定过程指令边界；开启 λ 提升时不动点迭代沿调用图向上传递跨层引用变量地址参数 |
| `selectInstructions` | `src/backend/targets.cpp` | 将 P-code 切分基本块并选择低级指令 | 目标 `Module` 与 `Program` | 结构化基本块指令序列 | 按跳转入口分块并将栈式 P-code 翻译为供 Wasm 与 LLVM 共享的显式内存读写、算术与调用操作 |
| `emit_wasm` | `src/wasm/emit_wasm.cpp` | 发射 WebAssembly 二进制与 WAT 文本 | `Program`、非局部策略与输出模式 | `.wasm` 二进制或 `.wat` 文本 | 线性内存模拟活动记录栈，块间跳转编码为 `loop`/`br_table` 分派器，共用一次发射产出二进制与文本 |
| `emit_llvm` | `src/llvm/emit_llvm.cpp` | 发射 LLVM IR（opaque pointer）文本 | `Program` 与非局部策略 | `.ll` LLVM IR 源码 | 将每个过程映射为带帧基址参数的 LLVM 函数，显式插桩除零、`INT_MIN / -1` 与越界运行时检查 |
| `run_course_command` | `src/driver/course_commands.cpp` | 路由 `explain` / `quiz` / `check` 教学命令 | 子命令名与 CLI 参数表 | 退出码及文本/JSON 输出 | 解析源语言、档位、位置与种子参数，调用中端管线及可选后端运行轨迹，统一输出结果与错误码 |

---

## 16.3 带注释关键代码片段

按课程设计报告打印版要求，下节精选四位成员最具代表性的 **8 段核心算法源码**（每人 2 段），均按「文件 + 函数名」从基线 `e4ee34f` 真实源码原样提取，保留原始清晰中文注释。

### 16.3.1 A 侧（前端）：词法扫描总控与算符优先表构造

1. **`src/lex/lexer.cpp` — `Lexer::next`**（手写 DFA 单遍按需出词总控）：

```cpp
// 课件第 3 章 S10–S13 的扫描总控。输入当前游标，输出下一合法单词或 EOF。
// 初态按首字节选择标识符、整数或符号分支，遇到坏输入上报后重新进入初态。
Token Lexer::next() {
  for (;;) {
    skip_whitespace();
    const auto begin = position_;
    if (at_end()) return make_token(Kind::Eof, begin);

    const char first = peek();
    if (is_letter(first)) return scan_word();
    if (is_digit(first)) return scan_integer();

    const auto symbol = match_symbol(first, peek(1));
    if (symbol.bytes != 0) {
      advance(symbol.bytes);
      return make_token(symbol.kind, begin);
    }
    if (first == ':') {
      advance();
      report(diag_code::kIncompleteAssign, begin, "孤立的冒号，赋值符号应写成 :=");
    } else {
      skip_invalid();
    }
  }
}
```

2. **`src/grammar/opg.cpp` — `OpgTable::build`**（完整原样：FIRSTVT / LASTVT 不动点迭代与优先关系表构造）：

```cpp
OpgTable OpgTable::build() {
  OpgTable out;
  const auto& prods = subgrammar();

  // ---- FIRSTVT / LASTVT 不动点迭代（课件第 5 章 S38–S40）----
  //
  // 教材三条规则，只看右部的前两个符号（P -> X1 X2 …）：
  //   P -> a …       ⇒ a ∈ FIRSTVT(P)
  //   P -> Q a …     ⇒ a ∈ FIRSTVT(P)
  //   P -> Q …       ⇒ FIRSTVT(Q) ⊆ FIRSTVT(P)
  // 子文法无 ε 产生式；「再看第三、四个符号」不会新增终结符（Q 不可空，
  // Q 之后能出现的首终结符只可能是紧跟的那个），所以扫两个符号就够。
  // LASTVT 是它的镜像，对称地从右往左看。
  //
  // 迭代到不动点：子文法左递归（E -> E + T），必须反复扫到集合不再变化为止。
  bool changed = true;
  while (changed) {
    changed = false;
    for (const Prod& p : prods) {
      auto& fv = out.firstvt_[static_cast<int>(p.lhs)];
      auto& lv = out.lastvt_[static_cast<int>(p.lhs)];

      // FIRSTVT：右部第 1、2 个符号。
      if (!p.rhs.empty()) {
        const Sym& first = p.rhs[0];
        if (first.terminal) {
          if (!contains(fv, first.tok)) { fv.push_back(first.tok); changed = true; }
        } else {
          auto it = out.firstvt_.find(static_cast<int>(first.nt));
          if (it != out.firstvt_.end() && merge(fv, it->second)) changed = true;
          // P -> Q a …：Q 不可空，紧跟的终结符也算首终结符。
          if (p.rhs.size() > 1 && p.rhs[1].terminal) {
            if (!contains(fv, p.rhs[1].tok)) { fv.push_back(p.rhs[1].tok); changed = true; }
          }
        }
      }

      // LASTVT：右部倒数第 1、2 个符号。
      if (!p.rhs.empty()) {
        const Sym& last = p.rhs.back();
        if (last.terminal) {
          if (!contains(lv, last.tok)) { lv.push_back(last.tok); changed = true; }
        } else {
          auto it = out.lastvt_.find(static_cast<int>(last.nt));
          if (it != out.lastvt_.end() && merge(lv, it->second)) changed = true;
          // P -> … a Q：Q 不可空，紧邻的终结符也算末终结符。
          if (p.rhs.size() > 1 && p.rhs[p.rhs.size() - 2].terminal) {
            const TokenKind tok = p.rhs[p.rhs.size() - 2].tok;
            if (!contains(lv, tok)) { lv.push_back(tok); changed = true; }
          }
        }
      }
    }
  }

  // ---- 优先关系表 ----
  const auto n = static_cast<std::size_t>(TokenKind::Count_);
  out.table_.assign(n, std::vector<OpgRelation>(n, OpgRelation::None));

  for (const Prod& p : prods) {
    for (std::size_t i = 0; i + 1 < p.rhs.size(); ++i) {
      const Sym& a = p.rhs[i];
      const Sym& b = p.rhs[i + 1];

      // 规则 (2)：a ≐ b（终结符-终结符相邻）
      if (a.terminal && b.terminal) {
        out.table_[static_cast<std::size_t>(a.tok)][static_cast<std::size_t>(b.tok)] =
            OpgRelation::Equal;
        continue;
      }

      // 规则 (1)：a ⋖ b（a 终结符，b 非终结符 → a ⋖ FIRSTVT(b)）
      if (a.terminal && !b.terminal) {
        auto it = out.firstvt_.find(static_cast<int>(b.nt));
        if (it != out.firstvt_.end()) {
          for (TokenKind t : it->second) {
            out.table_[static_cast<std::size_t>(a.tok)][static_cast<std::size_t>(t)] =
                OpgRelation::Less;
          }
        }
        continue;
      }

      // 规则 (3)：a ⋗ b（a 非终结符，b 终结符 → LASTVT(a) ⋗ b）
      if (!a.terminal && b.terminal) {
        auto it = out.lastvt_.find(static_cast<int>(a.nt));
        if (it != out.lastvt_.end()) {
          for (TokenKind t : it->second) {
            out.table_[static_cast<std::size_t>(t)][static_cast<std::size_t>(b.tok)] =
                OpgRelation::Greater;
          }
        }
        continue;
      }
      // 非终结符-非终结符：子文法里不出现（左递归里相邻符号总有终结符）。
    }
  }

  return out;
}
```

### 16.3.2 B 侧（中端）：拉链回填与溯源 DAG 源码回溯

1. **`src/ir/quad_builder.cpp` — `QuadBuilder::backpatch`**（原子回填与账本登记）：

```cpp
// 方案 §7.2，课件第 7 章拉链回填。输入待填链与目标下标，改写并登记每处 res。
// 先核对整条链，再准备账本，避免检查失败时回填一半。
void QuadBuilder::backpatch(const PatchList& list, std::uint32_t target, ProvId prov) {
  require_pending(list);
  if (target > nextquad()) throw std::logic_error("回填目标超过当前下一条四元式");

  auto& f = current().function;
  const auto after = Operand::quad_index(target);
  PatchEntry event{ledger_.size(), PatchOp::Backpatch, f.proc, prov,
                   {list.sites_},  list.sites_,        target, {}};
  event.changes.reserve(list.sites_.size());
  for (auto site : list.sites_) event.changes.push_back({site, f.code[site].res, after});
  ledger_.push_back(std::move(event));
  for (auto site : list.sites_) f.code[site].res = after;
}
```

2. **`src/explain/prov_registry.cpp` — `ProvRegistry::source_of`**（BFS 源码区间回溯）：

```cpp
// 契约 §7：优先自身区间，再按广度和父节点顺序返回最近的来源。
std::optional<SourceRange> ProvRegistry::source_of(ProvId id) const {
  const auto& record = at(id);
  if (record.range) return record.range;
  std::vector<ProvId> pending = record.parents;
  std::unordered_set<ProvId> seen(pending.begin(), pending.end());
  for (std::size_t i = 0; i < pending.size(); ++i) {
    const auto& candidate = at(pending[i]);
    if (candidate.range) return candidate.range;
    for (auto parent : candidate.parents) {
      if (seen.insert(parent).second) pending.push_back(parent);
    }
  }
  return std::nullopt;
}
```

### 16.3.3 C 侧（优化）：必经结点迭代与循环代码外提判定

1. **`src/opt/loops.cpp` — `dominators`**（课件第 10 章必经结点不动点算法）：

```cpp
/*
 * 函数：dominators
 * 功能：求每个结点的必经结点集 D(n)
 * 输入：g 程序流图
 * 输出：dom[n][d] 为 true 表示 d 是 n 的必经结点
 * 实现思想：课件的迭代算法。D(首结点) = {首结点}，其他结点的初值是全部结点；
 *           然后反复用 D(n) = {n} ∪ (n 的所有前驱 p 的 D(p) 的交集) 去更新，直到不再变化。
 *           从首结点走不到的块不参加计算
 */
Dominators dominators(const FlowGraph& g) {
  std::size_t n = g.blocks.size();
  Dominators dom(n, std::vector<bool>(n, false));
  if (n == 0) return dom;
  std::vector<bool> reachable = reachable_blocks(g);

  // 初值：首结点只有自己；其他能走到的结点取全集（只算能走到的结点）
  dom[0][0] = true;
  for (std::size_t k = 1; k < n; k++) {
    if (!reachable[k]) continue;
    for (std::size_t d = 0; d < n; d++) dom[k][d] = reachable[d];
  }

  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t k = 1; k < n; k++) {
      if (!reachable[k]) continue;
      // 求所有前驱的 D 的交集
      std::vector<bool> next(n, true);
      bool any_pred = false;
      for (std::size_t p : g.blocks[k].pred) {
        if (!reachable[p]) continue;  // 走不到的前驱不影响必经关系
        any_pred = true;
        for (std::size_t d = 0; d < n; d++) next[d] = next[d] && dom[p][d];
      }
      if (!any_pred) next.assign(n, false);
      next[k] = true;  // 再并上 n 自己
      if (next != dom[k]) {
        dom[k] = next;
        changed = true;
      }
    }
  }
  return dom;
}
```

2. **`src/opt/licm.cpp` — `judge`**（完整原样：代码外提三条件、不活跃条件、防除零与扩展拆分判定）：

```cpp
/*
 * 函数：judge
 * 功能：检查不变运算 s：A := B op C 能不能外提（课件 S24）
 * 输入：st 当前循环的状态；s 不变运算的下标；moved[i] 第 i 条是否已经决定外提；
 *       temp 要新开临时量时它的名字
 * 输出：Verdict：怎么处理，以及备注的内容
 * 实现思想：逐个检查三个条件：(i) s 所在结点是不是每个出口结点的必经结点；
 *           (ii) A 在循环里有没有别的定值（call 也算）；(iii) 循环里引用 A 的地方，
 *           到达的定值是不是只有 s。条件① = (i)(ii)(iii)，条件② = A 离开循环后不活跃 + (ii)(iii)。
 *           另外还要求：除数不能可能为 0，运算对象在循环里的定值已经外提。
 *           对 A 的赋值不能外提时，如果运算本身不变，就只把运算提出去，存进新临时量
 */
static Verdict judge(const MotionState& st, std::size_t s, const std::vector<bool>& moved,
                     const std::string& temp) {
  const Module& m = *st.m;
  const Function& f = *st.f;
  const LoopAnalysis& a = *st.a;
  const Loop& loop = *st.loop;
  const Quad& q = f.code[s];
  Var A;
  as_var(m, q.res, A);
  std::string name = var_name(m, A);
  std::size_t block = a.g.block_of[s];

  // (i) s 所在结点是不是所有出口结点的必经结点
  bool has_undominated = false;
  std::size_t undominated_exit = 0;
  for (std::size_t e : loop.exits) {
    if (!a.dom[e][block]) {
      has_undominated = true;
      undominated_exit = e;
      break;
    }
  }
  // (ii) A 在循环里别的地方还有没有定值（call 可能改写变量，也算）
  bool has_other_def = false;
  std::size_t other_def = 0;
  for (std::size_t i : st.quads) {
    if (i != s && may_define(m, f, i, A)) {
      has_other_def = true;
      other_def = i;
      break;
    }
  }
  // (iii) 循环里引用 A 的地方，到达的定值是不是只有 s
  bool has_other_reach = false;
  std::size_t other_reach = 0;
  for (std::size_t i : st.quads) {
    if (a.ud[i].use.count(A) == 0) continue;
    std::vector<std::size_t> defs = a.rd.defs_of(i, A);
    if (defs.size() != 1 || defs[0] != s) {
      has_other_reach = true;
      other_reach = i;
      break;
    }
  }
  // A 离开循环后是不是还活跃
  bool live_after = a.live_after(loop, A);
  // 除数可能为 0
  bool may_trap = false;
  if (q.op == QOp::Div || q.op == QOp::Mod) {
    int divisor = 0;
    may_trap = !constant_of(m, q.a2, divisor) || divisor == 0;
  }
  // 第 3 步：运算对象在循环里的定值必须已经外提
  bool has_pending = false;
  std::string pending;
  const Operand* operands[2] = {&q.a1, &q.a2};
  for (int k = 0; k < 2; k++) {
    Var v;
    if (!as_var(m, *operands[k], v)) continue;
    std::vector<std::size_t> defs = a.rd.defs_of(s, v);
    bool defined_in_loop = false;
    for (std::size_t d : defs) {
      if (site_in_loop(st, d)) defined_in_loop = true;
    }
    if (!defined_in_loop) continue;  // 定值都在循环外，不用等
    // 在循环里有定值：要它是唯一的到达定值、而且已经决定外提了才行
    // （先判断 defined_in_loop 再看 moved，不然 defs[0] 可能是入口定值，下标越界）
    bool already_moved = (defs.size() == 1 && moved[defs[0]]);
    if (!already_moved) {
      has_pending = true;
      pending = var_name(m, v);
    }
  }

  bool cond1 = !has_undominated && !has_other_def && !has_other_reach;
  bool cond2 = !live_after && !has_other_def && !has_other_reach;
  std::string what = quad_text(m, q) + " 是循环（入口 " + block_name(loop.header) + "）的不变运算";
  Verdict v;

  // 满足条件①或②，可以整条外提
  if ((cond1 || cond2) && !may_trap && !has_pending) {
    v.action = MOVE_HOIST;
    v.message = "代码外提：" + what + "，提到前置结点。";
    if (cond1) {
      v.message += "满足条件①：所在结点 " + block_name(block) + " 是全部出口结点的必经结点";
    } else {
      v.message += "满足条件②：" + name + " 离开循环后不再活跃";
    }
    v.message += "，" + name + " 在循环中只有这一处定值，循环中 " + name + " 的引用只有它能到达";
    return v;
  }

  // 不能整条外提，记下原因
  std::vector<std::string> why;
  if (has_undominated && live_after) {
    why.push_back("所在结点 " + block_name(block) + " 不是出口结点 " + block_name(undominated_exit) +
                  " 的必经结点（条件①(i)），而且 " + name + " 离开循环后仍活跃（条件②）");
  }
  if (has_other_def) {
    if (f.code[other_def].op == QOp::Call) {
      why.push_back("第 " + std::to_string(other_def) + " 条 call 可能改写 " + name + "（条件①(ii)）");
    } else {
      why.push_back(name + " 在循环中第 " + std::to_string(other_def) + " 条还有定值（条件①(ii)）");
    }
  }
  if (has_other_reach) {
    why.push_back("循环中第 " + std::to_string(other_reach) + " 条引用的 " + name +
                  " 还能由别的定值到达（条件①(iii)）");
  }

  // 课件以外的扩展：三个条件管的是对 A 的赋值。运算 B op C 本身不变、不会出错时，
  // 只把运算提到前置结点存进新临时量，原处改成 A := 新临时量。新临时量只在原处引用一次，
  // 循环里没有别的定值，离开循环后也不活跃，对它三个条件都成立
  if (is_arith(q.op) && !may_trap && !has_pending) {
    v.action = MOVE_SPLIT;
    v.message = "代码外提（新临时量）：" + what + "，但对 " + name + " 的赋值不能外提：" +
                join_reasons(why) + "。只把运算提到前置结点存入 " + temp + "，原处改成 " + name +
                " := " + temp + "（课件条件之外的扩展：" + temp + " 只在原处引用，三个条件对它都成立）";
    return v;
  }

  if (may_trap) why.push_back("除数可能为 0，循环可能一次都不执行，外提会凭空产生运行时错误");
  if (has_pending) why.push_back("运算对象 " + pending + " 在循环中的定值没有外提");
  v.message = what + "，但不能外提：" + join_reasons(why);
  return v;
}
```

### 16.3.4 D 侧（后端）：32 位补码回绕算术与可逆调试回退

1. **`src/vm/vm.cpp` — `binary`**（宽整数防 UB 回绕与向零截断除法）：

```cpp
// 先用宽整数运算，再取低 32 位。除法保留 C++ 的向零截断规则。
static int binary(int op, int x, int y) {
  switch (op) {
    case 2: return static_cast<int>(static_cast<int64_t>(x) + y);
    case 3: return static_cast<int>(static_cast<int64_t>(x) - y);
    case 4: return static_cast<int>(static_cast<int64_t>(x) * y);
    case 5: return static_cast<int>(static_cast<int64_t>(x) / y);
    case 7: return static_cast<int>(static_cast<int64_t>(x) % y);
    case 8: return x == y;
    case 9: return x != y;
    case 10: return x < y;
    case 11: return x >= y;
    case 12: return x > y;
    default: return x <= y;  // 子码 13 已在调用处检查
  }
}
```

2. **`src/vm/vm.cpp` — `VM::back`**（增量 `Delta` 单步反向执行）：

```cpp
bool VM::back() {
  if (!opt.history || !steps) return false;
  restore(log[--steps]);
  writes.clear();
  // 调试器看到的始终是当前时间点上一条指令的写集合，连续向后查观察点也适用。
  if (steps)
    for (auto cell : log[steps - 1].cells) writes.push_back(cell.first);
  return true;
}
```

---

## 16.4 端到端测试用例分类汇总表

纸质打印版报告为控制篇幅，仅列出由脚本扫描 `tests/cases/**/meta.json`（基线 `e4ee34f`，`status == "active"`）自动统计的分类汇总表；全部 **207 个**端到端用例源码、期望输出与元数据完整收录于随附代码仓库的 `tests/cases/` 目录中，并可通过 `python3 tests/run_cases.py --pl0 <pl0> --coverage` 一键复测。

| 用例目录 | 源语言 | 总数 | 正常运行（`run`） | 编译报错（`compile-error`） | 运行报错（`runtime-error`） | 代表性用例 |
|---|---|---:|---:|---:|---:|---|
| `classic/` | PL/0 | 28 | 28 | 0 | 0 | `ackermann`、`armstrong`、`binary`、`hanoi`、`sum_series` |
| `cminus/` | C− | 7 | 3 | 3 | 1 | `gcd`、`sort`、`e3010_const_oob`、`e3012_int_main` |
| `errors/` | PL/0 | 38 | 2 | 34 | 2 | `e2001–e2014` 语法负例、`e3001–e3009` 语义负例、`vm_div_zero` |
| `grammar/` | PL/0 | 1 | 1 | 0 | 0 | `coverage_full`（补齐全部 69/69 产生式覆盖） |
| `lex/` | PL/0 | 3 | 0 | 3 | 0 | `incomplete_assign`、`integer_out_of_range`、`invalid_character` |
| `m0/` | PL/0 | 4 | 4 | 0 | 0 | `arithmetic`、`branch_loop`、`fact_recursive`、`nested_call` |
| `m1/` | PL/0 | 1 | 1 | 0 | 0 | `write_expr`（M1 贯通里程碑） |
| `m3/` | PL/0 | 3 | 3 | 0 | 0 | `call_args`、`nested_control`、`textbook_s23` |
| `m4/` | PL/0 | 2 | 2 | 0 | 0 | `explain_fact`、`quiz_fact` |
| `m6/` | PL/0 | 1 | 1 | 0 | 0 | `textbook_attr`（课件属性文法验证例） |
| `opt/` | PL/0 | 36 | 33 | 0 | 3 | `textbook_p284`、`licm_condition1–3`、`sr_multiply`、`iv_overflow` |
| `runtime/` | PL/0 | 28 | 23 | 0 | 5 | `three_levels`、`static_scope`、`value_params`、`deep_recursion` |
| `runtime/backend/` | PL/0 | 55 | 46 | 0 | 9 | `recursive_shadow`、`division_in_arg`、`alternating_io` |
| **合计** | **PL/0 200 + C− 7** | **207** | **147** | **40** | **20** | **0 个 `todo` 用例；207/207 全部通过** |
