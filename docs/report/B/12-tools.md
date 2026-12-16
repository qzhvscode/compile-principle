# 第 12 章　开发与演示工具

> 负责人：全组（钱梓恒统稿；专题材料见 [../A/07-formatter.md](../A/07-formatter.md)、[../A/08-lsp.md](../A/08-lsp.md)、[../D/debug.md](../D/debug.md)）。
> 对应合规条目：**C23**（答辩讲解与自测）、**C24**（规范报告与图表自动化）、**C25**（分发包与现场演示）；独创点 **③**（答辩自测与手算核对）、**⑧**（可逆调试器）、**⑫**（报告图表程序生成）。

PL/0 Lens 不仅是一个能够把 PL/0 与 C− 源码编译为目标代码并执行的编译器，更是一套面向编译原理教学、手算核对与课堂演示的完整工具链。所有工具均围绕同一核心库 `libpl0core` 与公共契约构建，避免工具与编译器出现口径分叉。

---

## 12.1 统一命令行子命令总表

命令行入口 `src/driver/main.cpp` 共登记 **23 个子命令**，其中 **21 个已实现并投入回归测试**，**2 个（`lint`、`test`）在 `pl0 help` 中显式标为 `[待实现]`（执行退出码为 2）**。下表逐条给出各子命令的职责、一条可复现的实测命令与当前状态：

| 子命令 | 负责人 | 主要用途 | 可运行实测命令（仓库根目录执行） | 预期退出码与状态 |
|---|---|---|---|---|
| `run` | D | 编译并在栈式机运行（支持 PL/0、C−、`-O0/-O1/-O2`、`--remarks`、`--json`） | `pl0 run examples/fact.pl0 --input=5`（输出 `120`） | `0` · 已实现 |
| `build` | D | 仅编译输出目标文件（P-code、WAT、Wasm、LLVM IR） | `pl0 build examples/fact.pl0 --target=wasm -o fact.wasm` | `0` · 已实现 |
| `exec` | D | 直接解释执行 `.pcode` 目标文件 | `pl0 build examples/fact.pl0 -o fact.pcode && pl0 exec fact.pcode --input=3`（输出 `6`） | `0` · 已实现 |
| `dump` | 全组 | 导出各阶段中间视图（`tokens`/`events`/`symtab`/`xref`/`quad`/`opt_quad`/`backpatch`/`prov`/`parse_tree`/`ast`/`annotated_tree`/`attribute_graph`/`postfix`/`triples`/`indirect_triples`/`pcode` 等） | `pl0 dump examples/fact.pl0 --what=symtab,quad --json` | `0` · 已实现 |
| `trace` | D | 逐条打印 VM 执行轨迹（`I/T/B/P` 寄存器与帧状态） | `pl0 trace examples/fact.pl0 --input=3` | `0` · 已实现 |
| `fmt` | A | 无损格式化 PL/0 源码（支持 `--check`、`--write`） | `pl0 fmt tests/cases/m0/arithmetic/prog.pl0 --check`（规范文件返 `0`；未规范如 `examples/fact.pl0` 返 `1`） | `0`（已规范）/ `1`（待改） · 已实现 |
| `lsp` | A | 启动零依赖 JSON-RPC 2.0 语言服务器（stdio） | `python3 tools/lsp_smoke.py --pl0 <pl0>` | `0` · 已实现 |
| `lint` | B | 独立静态检查入口（规划用于未赋值/未使用等批量静态告警） | `pl0 lint examples/fact.pl0`（查看说明用 `pl0 help lint` 返 `0`） | `2` · **待实现** |
| `explain` | B/D | 查询诊断编号百科，或按源码 `行:列` 执行全链路溯源讲解 | `pl0 explain examples/fact.pl0 --at 6:5 --input=3` | `0` · 已实现 |
| `quiz` | B/D | 基于真实编译结果生成确定性答辩自测题并自动判题 | `pl0 quiz examples/fact.pl0 --seed 1 --count 5 --answers` | `0` · 已实现 |
| `check` | B/D | 逐项核对学生手算结果并定位首个差异（9 类核对器） | `pl0 check examples/fact.pl0 --what=quad --answer tests/cases/m0/fact_recursive/expected-quads.md` | `0` · 已实现 |
| `grammar` | A | 导出文法集合（FIRST/FOLLOW/SELECT）、LL(1)/SLR 表与 EBNF 铁路图 | `pl0 grammar --first --follow --select --ll1` | `0` · 已实现 |
| `dfa` | A | 词法正规式 → NFA → 最小 DFA、与手写 DFA 等价性判定及表驱动扫描 | `pl0 dfa --equiv` | `0` · 已实现 |
| `coverage` | A | 统计严格 PL/0 语料的产生式覆盖率（合规 C02 证据） | `pl0 coverage $(find tests/cases -name "prog.pl0" \| sort)`（全语料覆盖 69/69） | `0` · 已实现 |
| `fix` | A | 对含语法错误的程序给出代价最小的单词级修复建议 | `pl0 fix tests/cases/errors/syntax/e2007-root-end/prog.pl0` | `0` · 已实现 |
| `fuzz` | A | 随机程序生成、四引擎一致性检验与单词级变异测试 | `pl0 fuzz check --count=100 --seed=1` | `0` · 已实现 |
| `debug` | D | 交互式命令行可逆调试（断点、单步、后退、查看/改写变量） | `echo q \| pl0 debug examples/fact.pl0 --input=3` | `0` · 已实现 |
| `session` | D | 面向调试适配器的 JSON 交互会话接口 | `python3 tests/backend/debug_protocol.py <pl0>` | `0` · 已实现 |
| `profile` | D | 执行剖析（行计数、静态链跳数、调用树对比） | `pl0 profile examples/backend/captures.ir --nonlocal=chain` | `0` · 已实现 |
| `test` | C | 内置测试用例运行器（当前由 `ctest` 与 `tests/run_cases.py` 承担） | `pl0 test`（查看说明用 `pl0 help test` 返 `0`） | `2` · **待实现** |
| `doctor` | D | 检查编译器版本、C++ 标准并列出模块进度登记表 | `pl0 doctor` | `0` · 已实现 |
| `version` | D | 输出当前版本号 | `pl0 version` | `0` · 已实现 |
| `help` | D | 输出全部子命令总览或单命令详细用法 | `pl0 help explain` | `0` · 已实现 |

---

## 12.2 答辩自测引擎（`pl0 quiz`）

为支撑合规条目 **C23**（答辩抽问与成员互测），中端 `src/quiz/quiz.{hpp,cpp}` 直接消费真实编译产物 `CompileResult`，自动出题、生成带证据的标准答案，并对 JSON 作答文件执行离线判题。随机抽题统一使用共享的 `SplitMix64` 伪随机数引擎（`src/core/random.hpp`），确保相同源码与相同 `--seed` 在 Windows、Linux、macOS 跨平台产生逐字节一致的题面。

系统共实现 **11 种题型**，按系统双档位自然划分：

| 档位 | 题型键名（`QuestionKind`） | 题型内容 | 对应课程章节 |
|---|---|---|---|
| `basic`（8 种基础题型） | `level_diff` | 非局部变量/过程调用的静态链层差计算 | 课件第 7、8 章 |
| `basic` | `frame_layout` | 活动记录内形参与局部变量相对偏移与帧宽 | 课件第 8 章 |
| `basic` | `backpatch_target` | 指定跳转四元式回填后的目标编号 | 课件第 7 章 S71–S82 |
| `basic` | `backpatch_order` | 拉链回填账本的操作次序与被改写位置 | 课件第 7 章 S71–S82 |
| `basic` | `postfix` | 指定表达式或语句段的逆波兰式 | 课件第 7 章 S7–S25 |
| `basic` | `triples` | 直接三元式序列及下标引用关系 | 课件第 7 章 S7–S25 |
| `basic` | `indirect_order` | 间接三元式存储表与执行顺序表 `order` | 课件第 7 章 S7–S25 |
| `basic` | `semantic_rule` | 给定源码片段应触发的静态语义检查规则与诊断编号 | 课件第 6、7 章 |
| `advanced`（3 种高级题型） | `attribute_value` | 带注释分析树指定节点上的综合/继承属性值 | 课件第 6 章 S19–S24 |
| `advanced` | `attribute_dependency` | 属性依赖 DAG 中两属性间的直接依赖与回填边 | 课件第 6 章 S19–S24 |
| `advanced` | `explain_chain` | 按源码 `行:列` 追溯词法 → 符号 → 四元式链路 | 方案 §3.3 |

每道题均附带结构化 `Evidence`（视图名、键、源码区间与 `ProvId`），判题时支持临时量/符号别名等价映射（如 `s3` 与 `r`），避免机械字符串误判。除此之外，D 侧另提供配套脚本 `tools/backend/backend_quiz.py`，在运行态针对最深活动记录动态生成最多 14 种后端运行时题（SL/DL/RA、绝对地址、静态链跳数对比等），可导出 JSON 合并入答辩题库。

---

## 12.3 手算核对器（`pl0 check`）

在准备编译原理笔试与课程答辩时，学生通常需要手工推演 FIRST/FOLLOW 集、LL(1) 分析表、符号表、四元式表和回填账本。`src/quiz/handcheck.{hpp,cpp}` 设计了可扩展的 **`CheckerRegistry` 插件注册架构**，共内置 **9 类手算核对器**：

1. **中端翻译与运行布局 6 类（B 侧实现）**：
   - `quad`：解析 Markdown 表格或行文本四元式，支持自定义起始下标（`--base N`，兼容教材从 100 起编号）以及临时量双射匹配（学生将 `t0/t1` 写成 `T1/T2` 时按双射判定一致，但同一临时量混用不同名称会立即检出）；
   - `backpatch`：核对 `makelist`/`merge`/`backpatch` 回填账本，支持 `--bottom-up` 切换为高级档自底向上归约账本；
   - `symtab`：核对符号种类、层次、偏移、常量值与帧宽；
   - `xref`：核对每个符号的全部读写/调用引用位置与层差；
   - `frame`：核对各过程活动记录的槽位分配与 `frame_size`；
   - `forms`：核对逆波兰式、三元式与间接三元式多形式输出。
2. **文法集合与预测表 3 类插件（A 侧 PR #34 注册，基于内嵌严格文法 `strict_grammar()`，可在仓库外任意目录运行）**：
   - `first_follow`：按 `FIRST(X) = { ... }`、`FOLLOW(X) = { ... }` 解析核对，支持 `%only` 局部抽测；
   - `select`：支持按产生式编号 `SELECT(#k)` 或规则文本 `SELECT(A -> α)` 核对；
   - `ll1_table`：核对 `M[X, a] = #k` 预测分析表条目与冲突格子（支持 `%rows`、`%conflicts`）。

核对报告逐项标出 `ok` / `mismatch` / `missing` / `extra`，精准定位首个差异（`first_error`），若存在错误返回退出码 `1`，可直接接入自动化回归测试。例如对阶乘贯穿例标准四元式表执行 `pl0 check examples/fact.pl0 --what=quad --answer tests/cases/m0/fact_recursive/expected-quads.md`，21/21 条全部通过。

---

## 12.4 无损源码格式化（`pl0 fmt`）

源码格式化模块 `src/format`（详见 A 侧专题材料 [../A/07-formatter.md](../A/07-formatter.md)）仅复用 `Lexer` 与 `RecursiveDescentParser`，通过 `EventSink` 构建非终结符事件树后递归排版输出，不进入语义分析与优化器。

其核心特点有三点：一是通过文法节点 `SignOpt` 与 `AddOp`/`MulOp`/`RelOp` 准确区分一元正负号（紧贴操作数）与二元运算符（两侧加空格），克服纯 Token 流排版的歧义；二是严格无损保留标识符大小写与整数字面量原文，空行按原文相邻词行距在声明/语句边界封顶保留 1 行，确保二次格式化严格幂等；三是支持 `--check`（CI 检查）与 `--write`（原地写回），并在 Windows 下以二进制模式写出 LF 避免 CRLF 误判。对仓库全部 198 个 `.pl0` 用例及 500 个随机程序的实测验证了幂等性以及格式化前后四元式、符号表与 VM 执行步数的完全等价。

---

## 12.5 语言服务器（`pl0 lsp`）与 VS Code 扩展

`src/lsp` 使用零第三方依赖的 C++20 实现了基于 stdio 的 JSON-RPC 2.0 语言服务器，并在 `vscode/` 下提供配套扩展客户端配置（详见 A 侧专题材料 [../A/08-lsp.md](../A/08-lsp.md)）。

服务器在文档打开/修改时以 `RecursiveDescentParser` + `Profile::Advanced` 编译并缓存 `CompileResult` 与 `ExplainIndex`，完整实现了 `publishDiagnostics`、悬停 `hover`（整合符号信息、层差、关联四元式与诊断百科）、`definition`、`references`、`prepareRename`/`rename`（经重编译绑定检验防止跨作用域名字捕获）、`documentSymbol`、`foldingRange`、`formatting` 以及 `codeAction`（接入 `pl0 fix` 修复建议）。为准确处理含中文注释与多字节字符的源码，`src/lsp/convert.cpp` 实现了编译器 1 起行号 + UTF-8 字节列与 LSP 0 起行号 + UTF-16 码元列的双向换算。

> **验证环境边界声明**：`src/lsp` 已通过 `tests/unit/test_lsp.cpp` 进程内协议测试，以及 `tools/lsp_smoke.py` 启动真实 `pl0 lsp` 子进程完成端到端生命周期与 `vscode/**/*.json` 格式冒烟测试；**尚未在 VS Code 桌面图形界面中实机安装并启动该语言扩展**。

---

## 12.6 DAP 可逆调试器与离线运行面板

后端调试体系由 `pl0 session`（C++ VM 可逆执行会话）、`dap/`（Node.js 调试适配器与 VSIX 1.0.1 安装包）及 `dap/panel/index.html`（离线单页运行回放面板）三部分构成（详见 D 侧专题材料 [../D/debug.md](../D/debug.md)）。

1. **VS Code 可逆调试（DAP）**：通过 `dap/package_vsix.py` 打包为 `dap/pl0-lens-backend-1.0.1.vsix`，支持源码行断点、条件断点（如 `k == 2`）、数据观察点（值更改时中断）、活动变量在线改值重放，以及**单步后退（`stepBack`）**与**反向继续（`reverseContinue`）**。PR #54 修复了 Windows 盘符大小写差异导致断点失配的问题；
2. **离线交互回放面板（`dap/panel/index.html`）**：零后端依赖，浏览器直接打开即可载入 `dap/export-trace.js` 导出的 `trace.json`（上限 25,000 步），联动高亮源码、四元式、P-code 三栏，绘制活动记录静态链（实线）与动态链（虚线），并同屏对比 `-O0` 与 `-O2` 的指令步数与源码行执行热度。

> **图形界面验证环境声明**：DAP 可逆调试已在 **macOS 平台的 VS Code 扩展宿主**中实机验证条件断点、调用栈、静态链/动态链、单步后退与反向继续（见 [../D/13-test.md](../D/13-test.md) 13.4 节），离线面板已在 **本地 Chrome 浏览器**中打开验证并留存运行证据（`docs/report/D/evidence/递归阶乘_第34步.png`）；在 Windows 无开发环境的独立机器上双击启动 VSIX 交互调试仍待现场实机验收。

---

## 12.7 双形态编译工作台（`web/`：本地版 + WASM 离线单文件版）

`web/` 目录提供两套互补形态的浏览器编译工作台（PR #52 落地本地 HTTP 备用版，PR #56 升级为免后端纯浏览器离线单文件版，详见 [../../../web/README.md](../../../web/README.md)）：

1. **纯浏览器离线单文件工作台（`web/dist/pl0-workbench.html`，推荐）**：
   - **技术栈与构建产物**：基于 **TypeScript 7.0.2 + Monaco Editor 0.58.0 + Emscripten 7.0.5**（由 `node web/build.mjs` + `esbuild 0.28.2` 构建，也可直接从 GitHub Actions `Web Workbench (WASM + Monaco)` artifact 下载），将完整 C++20 `libpl0core` 编译为 WebAssembly（`.wasm` 约 2.12 MB，base64 内联），连同 Monaco 编辑器、样式、字体与全部内置示例打包为单个约 **6.8 MB** 的离线 HTML 文件；
   - **零网络离线运行与编辑体验**：拷贝至任意目录（含中文与空格路径）双击即可在 `file://` 下离线打开；提供 PL/0 与 C− 双语 Monarch 语法高亮、300 ms 停键自动编译与 `Ctrl+Enter` 立即编译、基于 `web/js/text.js` 的 UTF-8 字节位置换算与波浪线错误定位、标识符/诊断悬停提示、新建/打开/保存/另存为、**URL `#` 分享**、**浅色/深色主题切换**，且在 **1366×768** 课堂投影分辨率下主要内容无横向溢出；
   - **11 大教学阶段面板与 `basic` / `advanced` 一键切换**：支持双槽并排对比与三栏同色联动，覆盖 ① Token 流、② 规范事件与规则栈（由 `Enter`/`Exit` 还原）、③ 分析树 / AST、④ 带注释分析树 / 属性依赖图（`advanced` 档，虚线标示回填边）、⑤ 符号表与 `xref`、⑥ 回填账本（含 `advanced` 自底向上归约对拍与 `bottom_up_equal` 徽章）、⑦ 优化前后四元式对比与备注、⑧ CFG 控制流图（`web/src/cfg.ts` 计算）、⑨ P-code、⑩ 运行栈与活动记录（直接复用 `web/js/vm.js` 与加固深栈保底的 `web/js/stack.js`，静/动态链可视化并与 WASM 版 D 虚拟机逐步核对 `P`/`B`/`T`）、⑪ 在线答辩自测（接入 `quiz --json` 与 `--grade` 判题）；C− 自动锁定 `basic` 档位并置灰暂不提供的视图；
   - **WebAssembly 隔离与防卡死保护**：`WebAssembly.Module` 仅编译一次，每条命令实例化独立模块隔离静态状态；常规死循环触发虚拟机步数上限停下（提示「执行步数超限」），极端耗时命令**超过 10 秒自动终止并重建 Web Worker**（提示「已停止超时执行」），请求号严格防竞态。
2. **本地 HTTP 备用版（`python web/server.py` + `web/index.html`）**：
   - 不依赖 Node.js 与 Emscripten，在仓库根目录运行 `python web/server.py` 即可在 `127.0.0.1:8000` 启动服务（安全边界：仅监听 `127.0.0.1` 且校验 Host），直接调用本机 `pl0` 与 JS 解释器联动展示四元式、优化备注、P-code、运行栈与活动记录链；配套回归 `web/tests/check_vm.js`（CTest `web.vm` 608 组 / 全量 912 组）与 `web/tests/check_stack.js`（CTest `web.stack` 200 层深栈回归）全部通过。

> **验证环境与未实现边界声明**：纯浏览器离线单文件版已在 **Edge（Chromium）** 浏览器中实机验证 `file://` 双击加载、编辑、11 面板联动、档位切换与超时保护；同时如实声明：**四引擎真实分析栈动画**（当前规则栈由规范事件流还原而非展示四引擎各自表驱动内部栈）、**词法 DFA 状态动画**、**SSA 视图**与 **e-graph 等价饱和视图**尚未实现。

---

## 12.8 Windows 发布包演示与报告自动化工具链

1. **Windows 课堂发布包与自检（PR #53、#54）**：`tools/backend/package_release.py` 构建免依赖的 Release 压缩包（含静态链接 `pl0.exe`、典型示例、离线演示网页、`pl0-lens-backend-1.0.1.vsix`、`self-check.cmd` 与 `DEMO.cmd`）。脚本采用**临时目录原子发布**策略：先在临时路径生成压缩包并自动解压至含中文与空格的目录，执行 `self-check.cmd`（3 项核心用例 `3/3 PASS`）、`DEMO.cmd --test`（5 组课堂演示核对）以及从包内提取 VSIX 跑通调试协议测试，全部通过后才原子替换最终成品；课堂上双击 `DEMO.cmd` 即可按数字菜单 `1–6` 现场演示阶乘、帧地址、静态链与 Display 对比、循环优化、错误定位及离线回放，前 5 项不依赖 Python、Node 或 VS Code。
2. **报告图表与文档确定性工具链（`tools/report/`）**：
   - `tools/report/figures.py`：纯 Python 标准库零网络依赖，调用 `pl0 grammar --railroad` 与 `pl0 dump --profile=advanced` 一次性自动生成全部 47 张 SVG 与 5 个 DOT 文件（内置零边穿节点精确几何断言），连续两次运行逐字节一致；
   - `tools/report/check_functions.py`：自动解析「系统主要函数说明」一节函数表并逐行比对「系统代码」片段，校验全部核心函数与代码片段在声明的源码文件中真实一致，防止报告与代码脱节；
   - `tools/report/build_docx.py`：按课程设计模板规格将全组报告各节与 8 份专题附录确定性排版为标准 A4 Word 报告，自动调用 Inkscape 将矢量 SVG 渲染为 300 dpi 清晰位图，支持纵向/横向分节混排、跨页表头重复、SHA-256 逐字节可复现及 `--final` 终稿闸门校验。

---

## 可复现命令

```sh
pl0 help
pl0 build examples/fact.pl0 -o fact.pcode && pl0 exec fact.pcode --input=3
pl0 quiz examples/fact.pl0 --seed 1 --count 5 --answers
pl0 check examples/fact.pl0 --what=quad --answer tests/cases/m0/fact_recursive/expected-quads.md
pl0 fmt tests/cases/m0/arithmetic/prog.pl0 --check
pl0 fix tests/cases/errors/syntax/e2007-root-end/prog.pl0
python3 tools/lsp_smoke.py --pl0 <pl0>
python3 web/server.py --pl0 <pl0>
python3 tools/report/figures.py --pl0 <pl0> --out docs/report/figures
```
