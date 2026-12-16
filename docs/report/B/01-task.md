# 第 1 章　课程设计任务、合规矩阵与分工

> 负责人：钱梓恒（B）。对应合规条目：**C01**、**C21**、**C22**、**C23**、**C24**、**C25**。
> 本章所有统计数字均基于主干提交 `e4ee34f` 实跑对应命令取得，可现场复现。

## 1.1 课程设计总体目标

本小组实现的 **PL/0 Lens** 是一套面向课程教学与验证的 PL/0 编译—优化—执行系统，核心设计思路是“先严格、再透明、可验证”：

1. **严格落地课程大纲要求**：默认模式逐字实现教学大纲的 PL/0 严格 EBNF 与十条假想机指令（`LIT`、`OPR`、`LOD`、`STO`、`CAL`、`INT`、`JMP`、`JPC`、`RED`、`WRT`），不偷换语法与指令编码；
2. **一趟扫描与教学透明化**：用统一规范事件流解耦词法/语法前端与语义/中间代码翻译，配合全链路溯源有向无环图（`ProvRegistry`）支持按源码位置回溯单词、分析路径、AST、符号引用、四元式、回填记录、P-code 指令与运行时执行步；
3. **双语言共享中后端与多维度验证**：除 PL/0 外另行实现第二源语言 C−（共享同一 `Module` 四元式与后端栈式机），并以四引擎交叉对拍、Python 独立参考解释器三方差分、随机程序与变异模糊测试、242 个 C++ 单元测试和 207 个端到端用例作为回归门禁。

系统采用 **`basic` / `advanced` 双档位设计**：

| 档位 | 定位 | 开放能力（B/全组口径） |
|---|---|---|
| `basic`（默认） | 课程标准严格模式 | 严格文法与大纲十条指令；导出 `tokens`、`events`、`symtab`、`xref`、`quad`、`backpatch`、`prov`、`parse_tree`、`ast` 及逆波兰式/三元式/间接三元式；`pl0 explain <CODE>` 诊断百科；`pl0 quiz` 8 种基础题型；`pl0 check` 9 类手算核对中的基础核对（含文法 `first_follow` / `select` / `ll1_table`）；C− 当前运行于 `basic` 档位 |
| `advanced` | 教学进阶与双路对拍 | 共有视图与 `basic` 逐字节一致；额外开启自底向上归约回填对拍（`backpatch_bottom_up`、`reductions`、`bottom_up_equal`）、带注释分析树（`annotated_tree`）、属性依赖图（`attribute_graph`）、按源码位置全链路讲解（`pl0 explain <file> --at 行:列`）以及 `pl0 quiz` 3 种高级属性/溯源题型 |

## 1.2 合规矩阵（C01–C25）

通过 `python3 tests/run_cases.py --pl0 <pl0> --coverage` 实测统计，当前 `tests/cases/` 共有 **207 个 `active` 用例、0 个 `todo` 用例**，其中 18 条合规条目拥有直接端到端程序用例，其余 7 条（`C04`、`C05`、`C10`、`C22–C25`）通过专项工具、性能基准与工程文档提供可复核证据。逐条落实情况如下：

| 编号 | 合规要求要点 | 负责 | `run_cases` 用例数 | 确切证据路径或可复现验证方式 | 现状 |
|---|---|---|---:|---|---|
| C01 | 实现 PL/0 子集编译器，目标程序为假想栈式机汇编 | 全组 | 30 | `tests/cases/classic/**`、`examples/fact.pl0`、`pl0 run` | 已落实 |
| C02 | 覆盖大纲 EBNF 全部产生式及 `[ ]` / `{ }` 分支 | A | 4 | `pl0 coverage $(find tests/cases -name "prog.pl0" \| sort)` 实测 198 文件（31 错跳过）覆盖 **69/69** 产生式 | 已落实 |
| C03 | 词法分析：状态转换图、种别码、名字表、按需出词 | A | 3 | [../A/04-lexer.md](../A/04-lexer.md)、`pl0 dfa --equiv`、`tests/unit/test_dfa_lexer.cpp` | 已落实 |
| C04 | 语法分析（LL(1) / SLR / 算符优先等） | A | 0（专项测试） | 四引擎 `rd`/`ll1`/`slr`/`opg` 全部实现；`ctest -L engines`、`tools/cross_engine_check.py` 198 程序 0 不一致 | 已落实 |
| C05 | 一趟扫描，以语法分析为核心按需调用词法与翻译 | A、B | 0（契约测试） | `pl0 dump examples/fact.pl0 --what=events`、`engines.baseline`（4 份 M0 规范事件逐字节核对） | 已落实 |
| C06 | 建立常量、变量、过程的说明与引用信息联系 | B | 5 | `pl0 dump examples/fact.pl0 --what=xref`、`src/sema/symbol_table.cpp` | 已落实 |
| C07 | 高效符号表（名字栏 + 信息栏，查/插/删） | B | 3 | `src/sema/symbol_table.cpp`、`tests/unit/test_sema.cpp`、`tests/cases/errors/e3002_duplicate` | 已落实 |
| C08 | 出错定位（行列号）与错误性质，统一出错子程序 | A、B | 54 | `DiagSink::report`、[../../error-codes.md](../../error-codes.md)、`tests/cases/errors/**` | 已落实 |
| C09 | 出错后继续分析（词法与语法恢复） | A | 31 | 28 个 `E2001–E2014` 负例 + 3 个词法负例；`pl0 fuzz mutate` 10 万轮无异常 | 已落实 |
| C10 | 分析效率高（无回溯线性时间） | A、D | 0（基准实测） | [../D/13-test.md](../D/13-test.md) 13.3 节：1 万/10 万/100 万行连续 `write` 源码编译耗时实测（`rd` 0.044/0.397/4.631 s，`ll1` 0.037/0.414/4.849 s；含进程启动与写出，不含 SLR/OPG） | 部分实测（`rd`/`ll1`） |
| C11 | 解决非局部变量访问（静态链与层差） | B、D | 16 | `tests/cases/runtime/three_levels`、`tests/cases/m0/nested_call`、`pl0 trace` | 已落实 |
| C12 | 解决参数匹配与值参传递 | B、D | 11 | `tests/cases/errors/e3006_argument_mismatch`、`tests/cases/runtime/value_params` | 已落实 |
| C13 | 语法制导翻译：说明填符号表、语句产四元式 | B | 10 | `src/ir/translator.cpp`、`pl0 dump examples/fact.pl0 --what=symtab,quad` | 已落实 |
| C14 | 中间代码（四元式）与回填生成 | B | 10 | `src/ir/quad_builder.cpp`、`src/ir/bottom_up.cpp`、`pl0 dump --what=quad,backpatch` | 已落实 |
| C15 | 存储器分配与活动记录（SL/DL/RA，INT 含 3 单元） | D | 29 | [../D/10-codegen.md](../D/10-codegen.md)、`tests/cases/runtime/backend/**` | 已落实 |
| C16 | 目标代码十条指令与层差编码 | D | 19 | [../D/10-codegen.md](../D/10-codegen.md)、`src/backend/backend.cpp` | 已落实 |
| C17 | 假想栈式机结构（CODE/STACK 与 I/T/B/P 寄存器） | D | 1 | [../D/11-vm.md](../D/11-vm.md)、`src/vm/vm.cpp`、`tests/backend/vm_tests.cpp` | 已落实 |
| C18 | 编译正确自动解释执行并按输入输出结果 | D | 58 | `pl0 run examples/fact.pl0 --input=5` 输出 `120`；有错置 `executable=false` 拒绝执行 | 已落实 |
| C19 | 编译期相对偏移与运行期基址加偏移地址计算 | B、D | 23 | `pl0 explain examples/fact.pl0 --at 6:5 --input=3` 实测三层递归帧基址 `B=5/9/13`、`k` 地址 `8/12/16` | 已落实 |
| C20 | 代码优化（选做：基本块 DAG、循环外提、强度削弱与归纳变量删除） | C | 36 | [../C/08-opt.md](../C/08-opt.md)、[../C/evidence/opt-gain.md](../C/evidence/opt-gain.md)（144 程序/275 组输入，`-O2` 步数合计 −0.4%，核对不通过 0） | 已落实 |
| C21 | 系统设计合理、测试充分、根据输入得正确结果 | 全组 | 146 | `ctest` 21/21 全绿（含 `web.stack` 深栈回归）；`pl0_unit` 242/0；`oracle/check_cases.py` 核对 200 用例（跳过 7 个 C−）0 不一致 | 已落实 |
| C22 | 开发语言/环境、工具对比、文献综述与效率记录 | 全组 | 0（文档证据） | [../A/09-incremental.md](../A/09-incremental.md)（Flex/Bison 对照）、`docs/worklog/{A,B,C,D}.md`、[14-survey.md](14-survey.md)（第 14 章初稿已就绪） | 已落实（初稿） |
| C23 | 四人分工明确、各自讲解与答辩自测 | 全组 | 0（工具与文档） | 本章 1.3 节分工表、`pl0 quiz`（11 题型）、`pl0 check`（9 类手算核对）、[../D/答辩讲解.txt](../D/答辩讲解.txt) | 已落实 |
| C24 | 规范课程设计报告（含语法图、结构图、流程图、代码与测试） | 全组 | 0（报告目录） | `docs/report/{A,B,C,D}/` 全部 16 章初稿齐备（第 15 章待三人填心得）、[../figures/README.md](../figures/README.md) 47 张程序生成 SVG、`tools/report/build_docx.py` 确定性 Word 生成 | 进行中（待心得补齐后定稿） |
| C25 | 上交源码、典型用例结果、运行包与报告 | D、全组 | 0（打包脚本） | `tools/backend/package_release.py`（[../D/README.md](../D/README.md)，PR #53/#54 已补充 `DEMO.cmd` 与解压自检）；最终上交包待终稿合并后打包 | 进行中 |

## 1.3 四人分工与真实贡献统计

下表统计基于主干基线提交 `e4ee34f` 的真实 Git 历史（共 **163 条提交**）与 **截至 PR #56 的 50 个已合并 PR**，区分成员原定职责与实际接手推进情况：

| 角色 | 成员（Git 作者 / GitHub 账号） | 负责模块与核心产出 | 主干提交数 | 已合并 PR 归属 |
|---|---|---|---:|---|
| A（本人） | 刘有康（`刘有康` / `lyk060312`） | 文法工具（FIRST/FOLLOW/SELECT/LL(1)）、四套解析引擎初版、OPG 表驱动重写、正规式→NFA→最小 DFA 等价判定、产生式覆盖率、代价最小修复、随机与变异初版、第 4/5 章报告初稿 | 14 | 经早期分支合入主线，记录见 [../../worklog/A.md](../../worklog/A.md) 表一 |
| A（接手推进） | 钱梓恒（`qzhvscode` 代做/接手 A 侧任务） | T2 手写 DFA（#6）、A1 模糊验收（#26）、A2 内嵌文法与 SLR 恢复（#28）、A3 默认前端接入（#30）、A5/C-1 前端（#33）、A4 文法核对插件（#34）、A7 格式化器（#36）、A6 LSP 与 VS Code 扩展（#38）、A8 增量分析与 Flex/Bison 对照（#44） | 计入下栏 `qzhvscode` | 9 个 PR（`#6, #26, #28, #30, #33, #34, #36, #38, #44`），详见 [../../worklog/A.md](../../worklog/A.md) 表二 |
| B | 钱梓恒（`qzhvscode` 96 + `钱梓恒` 1） | 公共契约与契约同步（#48）、分层符号表与 `xref`、四元式构建与双路回填、三种课件 IR 形式、分析树/AST/属性图、全链路溯源与讲解、答辩自测与手算核对、C− 语义/翻译/端到端接入、`pl0 grammar --railroad` 语法图与报告自动图表生成器、文档对齐与 B 侧报告（#51）、纯浏览器 WASM + Monaco 离线工作台与 `modules.cpp` 校准（#56） | 97 | 23 个 B/工程 PR（`#1–#3, #7–#16, #18, #22, #35, #37, #40, #47, #48, #49, #51, #56`）+ 上述 9 个 A 侧 PR = 32 个 PR |
| C | 刘通良（`刘通良` / `fox-114514`） | 基本块与 DAG 局部优化、活跃变量与清理、必经结点/自然循环/代码外提、强度削弱与 32 位回绕不溢出归纳变量删除、Python 参考解释器与三方差分、81 个端到端用例、优化收益表脚本、第 8/9 章初稿、本地编译工作台 `web/`（#52）与 C 工作日志 | 29 | 11 个 PR（`#4, #19, #21, #23, #24, #29, #31, #41, #45, #50, #52`） |
| D | 金正扬（`金正扬` 21 + `YYY0702` 2） | P-code 代码生成与扩展指令、假想栈式机 VM（静态链/Display/可逆调试）、WebAssembly（λ 提升）与 LLVM IR 多目标后端、DAP 调试适配器与离线面板、主 CLI 接入、55 个后端运行时用例、修复 `StatementTail` 栈溢出（#39）、统一 C− 运行入口与打包自检（#53）、Windows 演示与断点修复（#54）、第 10/11/13 章初稿 | 23 | 7 个 PR（`#5, #17, #27, #39, #42, #53, #54`） |

> 复现 Git 统计命令（锁定基线提交 `e4ee34f`）：`git rev-list --count e4ee34f` 与 `git shortlog -sn e4ee34f`；PR 归属（截至 PR #56 共 50 个已合并 PR）见 `gh pr list --state merged --limit 100`。四位成员的详细日志分别见 [A.md](../../worklog/A.md)、[B.md](../../worklog/B.md)、[C.md](../../worklog/C.md)、[D.md](../../worklog/D.md)，无计时依据的工时统一标为「未记录」，不估填。

## 1.4 诚实边界与未实现项声明

为保证报告实事求是，下表列出原方案提及但当前主干（`e4ee34f`）**尚未实现或尚未在真实外部环境验证**的条目：

| 类别 | 具体条目 | 当前真实状态 |
|---|---|---|
| 未实现 CLI 子命令 | `pl0 lint`、`pl0 test` | 在 `pl0 help` 中明确标为 `[待实现]`，执行退出码为 2 |
| 未实现静态检查 | `S09`（可能未赋值使用）、`S10`（PL/0 数组扩展）、`S11`（PL/0 函数返回检查）、`S12`（不可达语句） | 仅在 [../../error-codes.md](../../error-codes.md) 登记设计草案，尚未编码实现（注：C− 复用 `E3010`/`E3011` 检查自身数组与函数返回） |
| 未实现前沿优化与验证 | `src/ssa`（SSA / SCCP / GVN）、`src/egraph`（等价饱和）、Z3 翻译确认 | `pl0 doctor` 标为 `[未开始]`，仓库中无对应实现 |
| 未实现教学动画 | 四引擎真实分析栈动画、DFA 状态动画 | 双形态编译工作台 `web/`（本地 HTTP 备用版与 TypeScript 7.0.2 + Monaco 0.58.0 + Emscripten 7.0.5 纯浏览器离线单文件版）已在 PR #52 与 PR #56 落地并在 Edge（Chromium）实测验证，但四引擎内部表驱动分析栈动画与词法 DFA 状态跳转动画尚未实现（当前规则栈面板由规范事件流 `Enter`/`Exit` 还原） |
| 工程记录缺口 | `docs/meetings/` 真实会议纪要 | `docs/meetings/` 目录存在（内含说明纪要格式的 `README.md`），但目录下尚无真实会议纪要；协作记录以 GitHub Issue/PR 评审与 `docs/worklog/` 为准 |
| 性能与优化边界 | 增量分析、扩展四元式优化、`-O2` 加速幅度 | 增量分析当前总耗时未低于全量（见 [../A/09-incremental.md](../A/09-incremental.md)）；C 侧优化器按函数粒度跳过：含扩展四元式的函数跳过（不含扩展操作与带结果 `Call` 的 C− 函数照常优化）；`-O2` 在 144 程序/275 组输入上总执行步数变化为 **−0.4%**（`1268527 → 1264008`），不主张整体显著提速 |
| 外部环境未实测项 | LLVM 产物 Windows 本机实跑、VS Code 语言扩展图形界面启动 | Windows 环境下未配置 Clang ≥ 17 实跑 `.ll`（由 D 侧在 macOS 环境复测）；`vscode/` 语言扩展仅完成 `tools/lsp_smoke.py` 真实 stdio 协议冒烟与 JSON 校验，未在 VS Code 桌面图形界面中实机启动验证（DAP 调试扩展已由 D 侧在 macOS VS Code 扩展宿主中实测，Windows 无开发环境实机双击仍待验收） |

> 注：`pl0 doctor` 读取的 `src/core/modules.cpp` 已在 PR #56（`e4ee34f`）按最新实测进度校准：全库 27 个登记模块中 **18 个 `[已完成]`**（含 `lsp`、`dap` 与更名为「编译工作台」的 `web`）、**7 个 `[进行中]`**（`src/grammar`、`src/sema`、`src/opt`、`src/llvm`、`src/driver`、`oracle`、`vscode`）、**2 个 `[未开始]`**（`src/ssa`、`src/egraph`）。

## 1.5 AI 辅助开发与人工审核说明

本小组在开发、测试与文档整理过程中合理使用了 AI 编程助手（如代码起草、单测构造、回归脚本核对、文档排版与交叉审查），并严格遵守以下人工把关边界：

1. **架构与契约由人工拍板**：公共头文件 `include/pl0/*.hpp`、事件流语义、错误编号、模块边界及核心契约与重大接口经 Issue/PR 同步与确认（如契约同步 Issue #46 对应的 PR #48 已合并）；
2. **所有产出经机器实测与审阅把关**：除 #38、#39、#40 外，截至 PR #56 的 50 个已合并 PR 在合并前均通过当时启用的全部 GitHub Actions CI（早期 4 项；PR #44 新增 Flex + Bison 任务后为 5 项，其中 #45 的检查仍为 4 项；PR #56 新增路径触发的 `Linux · Web 工作台（WASM + Monaco）` 后总计 6 项）。这三个 PR 合并时，CI 作业因账户计费限制未能启动；包含它们全部改动的主干提交 `9f21b62` 随后重跑，4 个平台全部通过。截至 PR #56 共 50 个已合并 PR 中，18 个队友 PR 里 GitHub 上有正式 Review 记录的是 16 个（`#4` 和 `#39` 无正式 Review 记录），均为以 `qzhvscode` 账号提交的评审并辅以 AI 独立审查与实测复核；核心算法（符号表层差、回填账本、四引擎对拍、DAG/循环优化、VM 执行）均配备手算标准样例与差分测试；
3. **如实记录**：各主要研发与文档 PR 均在 [../../worklog/A.md](../../worklog/A.md) 与 [../../worklog/B.md](../../worklog/B.md) 中如实标注 AI 辅助环节，不虚报工时。

## 可复现命令

```sh
pl0 help
pl0 doctor
python3 tests/run_cases.py --pl0 <pl0> --coverage
git rev-list --count e4ee34f
git shortlog -sn e4ee34f
```
