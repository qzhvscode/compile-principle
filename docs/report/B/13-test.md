# 第 13 章　全组测试与性能总览

> 负责人：全组（钱梓恒统稿；D 侧后端专项实测见 [../D/13-test.md](../D/13-test.md)，A 侧增量与 Flex/Bison 实测见 [../A/09-incremental.md](../A/09-incremental.md)，C 侧优化收益全表见 [../C/evidence/opt-gain.md](../C/evidence/opt-gain.md)）。
> 对应合规条目：**C02**、**C09**、**C10**、**C20**、**C21**。本章测试矩阵以主干基线提交 **`e4ee34f`** 为准。

---

## 13.1 全组测试矩阵总览（基线 `e4ee34f`）

PL/0 Lens 将核心单元测试、四引擎交叉对拍、三方差分、多目标差分、LSP 冒烟、Web 工作台逐帧对拍、深栈退栈回归与受控抽样模糊测试接入 `ctest` 及 GitHub Actions **6 项跨平台 CI**（`ci.yml` 覆盖 **Linux 与 Windows** 5 项：Linux GCC、Linux Clang + ASan/UBSan、Linux Flex + Bison、Windows MSVC、Windows MinGW g++；PR #56 新增路径触发的 `web.yml` 第 6 项：`Linux · Web 工作台（WASM + Monaco）`）；大规模全量模糊测试、全量三档收益表与全量 912 组工作台对拍则通过命令行手动复测（macOS 平台不在 CI 矩阵中，由 D 侧在 Apple Clang 17 下另加独立 LSP 浮点解析补丁后实测，该补丁不在主干）。下表汇总基线 `e4ee34f` 的全组核验结果，并明确区分 `CTest` 自动规模与手动全量规模：

| 测试项 | 可复现命令 | CTest 自动规模 | 手动全量规模 | 实测结果 | 基线提交 |
|---|---|---|---|---|---|
| C++ 单元测试套件 | `build/bin/pl0_unit`（`ctest -R "^unit$"`） | 242 个单测 | 同左（242 个单测） | **242 通过 / 0 失败** | `e4ee34f` |
| 端到端用例回归 | `python3 tests/run_cases.py --pl0 <pl0> --coverage` | 207 个 active 用例（0 todo） | 同左（PL/0 200 + C− 7） | **207 通过 / 0 失败** | `e4ee34f` |
| Python 参考解释器与三方差分 | `python3 oracle/check_cases.py <pl0>` | 200 个 PL/0（跳过 7 个 C−） | 同左 | 参考解释器与 `-O0/-O1/-O2` **0 不一致** | `e4ee34f` |
| 四引擎交叉对拍 | `python3 tools/cross_engine_check.py --pl0 <pl0>` | 198 个 `.pl0` 程序 | 同左 | 167 五视图全一致、31 首错一致、**0 不一致** | `e4ee34f` |
| 产生式覆盖率（C02） | `pl0 coverage $(find tests/cases -name "prog.pl0" \| sort)` | 未单独注册 CTest | 198 文件（31 错跳过） | **69 / 69（100%）** | `e4ee34f` |
| 随机程序四引擎对拍 | `pl0 fuzz check --count=10000 --seed=1` | 默认/遮蔽各 **300** 程序（`fuzz.random`） | **10,000** 程序（4 万次编译） | 0 错误诊断，事件/四元式/符号表/回填 **100% 一致** | `e4ee34f` |
| 单词级变异模糊测试 | `pl0 fuzz mutate tests/cases/m0/arithmetic/prog.pl0 --rounds=100000 --seed=1 --chain=2` | **3,000** 轮（`fuzz.mutate`） | **100,000** 轮（40 万次编译） | 零异常崩溃；**首错一致率 100%**，完整诊断一致率 **94.187%** | `e4ee34f` |
| 优化收益表与步数交叉核对 | `python3 tools/opt/gain_table.py <pl0>` | `opt/` 子集核对（`opt.gain`） | **144 程序 / 275 组输入** | `-O2` 总步数 `1268527 → 1264008`（约 **−0.4%**），**0 核对失败** | `e4ee34f` |
| 跨目标差分验证（VM/Wasm/LLVM） | `python3 tests/backend/differential.py <pl0> [--llvm]` | 207 程序（含 Node/Wasm，无 LLVM） | 同左（macOS 另加 `--llvm`） | 三档 × 静态链/Display + Wasm（含 λ 提升）**0 差异** | `e4ee34f` |
| 工作台 JS 解释器逐帧对拍 | `node web/tests/check_vm.js <pl0> [--levels=0,1,2]` | **608 组**（`-O0/-O2` 2 档，`web.vm`） | **912 组**（`-O0/-O1/-O2` 3 档） | `P/B/T` 寄存器、输出、总步数与错误 **0 差异** | `e4ee34f` |
| 工作台深栈退栈回归 | `node web/tests/check_stack.js <pl0>` | 200 层深递归退栈保底（`web.stack`） | 同左 | 浅栈无省略、深栈保底绘出 `B`/`T` 与主程序帧，**0 失败** | `e4ee34f` |
| WASM 内核与本机逐字节对拍 | `node web/tests/check_wasm.mjs --pl0 <pl0>` | `web.yml` 路径触发 CI 实跑 | **208 用例 / 825 条命令** | 与本机 C++ `pl0` 输出与退出码 **0 差异** | `e4ee34f` |
| 工作台面板与自测回归 | `node web/tests/check_panels.mjs --pl0 <pl0>` | `web.yml` 路径触发 CI 实跑 | 164 可编译 PL/0 规则栈 + 9 类自测 107 题 + CFG | 规则栈 100% 平衡、107 题 **100% 判对**、CFG 与 `fact_cfg.dot` 一致 | `e4ee34f` |
| LSP 协议真实子进程冒烟 | `python3 tools/lsp_smoke.py --pl0 <pl0>` | 完整生命周期 + 9 能力（`lsp.smoke`） | 同左 + `vscode/*.json` 校验 | 退出码 **0**，全部断言通过 | `e4ee34f` |
| Windows/Linux 发布包解压自检 | `python3 tools/backend/package_release.py <pl0> <zip>` | CI 的 Linux GCC / Windows MSVC 任务运行 | 中文空格目录解压 + `self-check` 3 项 + `DEMO.cmd --test` 5 组 | `3/3 PASS` + 5 组核对通过 + VSIX 协议通过 | `e4ee34f` |

> **本机 CTest 实测汇总**：在 Windows（UCRT64 GCC 14.2 Debug）环境下运行 `ctest --test-dir build --output-on-failure`，全部 **21 / 21** 项测试通过（含 `unit`、`engines.*`、`fuzz.*`、`cases`、`compliance`、`oracle.*`、`opt.gain`、`lsp.smoke`、`backend.*`、`cminus.cli`、`web.server`、`web.vm`、`web.stack`）。

---

## 13.2 优化收益与性能基准客观评估

### 13.2.1 `-O0 / -O1 / -O2` 优化收益实测（不夸大提速）

由 `tools/opt/gain_table.py` 在全部 144 个可正常结束的 PL/0 程序（275 组输入）上实测，并通过 `pl0 trace` 逐条计数与 `pl0 run --json` 步数双源核对（275/275 一致），合计指标如下：

| 指标 | `-O0` | `-O1` | `-O2` | `-O2` 相对 `-O0` |
|---|---:|---:|---:|---:|
| 四元式条数 | 2,570 | 2,419 | 2,382 | −7.3% |
| P-code 条数 | 4,876 | 4,519 | 4,485 | −8.0% |
| VM 执行总步数 | **1,268,527** | 1,264,309 | **1,264,008** | **−0.4%** |
| 乘除取模执行次数 | 36,765 | 34,849 | 34,067 | −7.3% |

本报告**如实指出 `-O2` 总执行步数变化仅约 −0.4%，不主张整体显著提速**，背后有三项客观原因（详见 [../C/08-opt.md](../C/08-opt.md) 8.7 节）：

1. **语料权重分布**：单一长循环程序 `classic/sum_series` 仅含加法累加，占总步数的 67%，没有可消除的循环不变运算或乘法；若按单个程序比值求几何平均，`-O2` 为 `-O0` 的 `0.883` 倍，专项循环优化用例 `opt/sr_nested` 与 `opt/licm_nested` 分别下降 `23.6%` 与 `16.7%`；
2. **假想机指令代价模型**：栈式机 VM 中乘法与加法同记为 1 步，强度削弱显著压低了 `opt/` 用例的乘除次数（`874 → 40` 次），但在步数口径上并不像真实硬件 CPU 那样体现数倍周期差；
3. **如实记录退化样例**：有 12 组输入在 `-O2` 下步数反增 2–12 步（主要来自零迭代循环的前置结点预计算，以及循环后仍活跃归纳变量的复写开销），另有 10 个程序峰值栈深增加 1–3 单元（源于跨多条四元式复用的临时量需落槽分配）。

### 13.2.2 规模编译耗时与多目标运行速度（平台口径隔离说明）

> **跨平台数据口径声明**：以下规模编译耗时与多目标运行中位数数据引自 D 侧 [../D/13-test.md](../D/13-test.md) 13.3 节，系在 **macOS arm64 · Apple Clang 17 · Release 构建**下实测取得（其中主干在 Apple Clang 17 下另应用了 D 侧独立的 LSP 浮点解析补丁，该补丁不在主干），**不与本机 Windows Debug 测试数据混列**，且仅覆盖实测的 `rd` 与 `ll1` 两个前端，不外推至 `slr`/`opg` 或任意嵌套深度程序。

- **编译规模线性扩展（macOS arm64 Release，连续 `write` 语句）**：10,000 / 100,000 / 1,000,000 行源码（分别对应 19,997 / 199,997 / 1,999,997 条 P-code），递归下降 `rd` 耗时依次为 `0.044 s` / `0.397 s` / `4.631 s`，表驱动 `ll1` 耗时依次为 `0.037 s` / `0.414 s` / `4.849 s`，大致呈线性 O(*n*) 增长；
- **多目标执行速度（macOS arm64 Release，50,000 行累加输出，含进程启动与写出，三次中位数）**：LLVM 本机程序 `5.1 ms` < C++ 栈式 VM `35.5 ms` < Node/WebAssembly `92.6 ms`。

---

## 13.3 典型真实缺陷与修复闭环

在跨模块联调、CI 回归与代码审查过程中，团队共拦截并闭环了数十处真实工程缺陷。下表精选 **7 个具有代表性的真实缺陷**，完整呈现「现象 → 定位 → 修复 → 回归测试 → PR 编号」闭环：

| # | 缺陷名称与 PR | 现象 | 根因定位 | 修复方案 | 回归固化 |
|---|---|---|---|---|---|
| 1 | 递归下降 `StatementTail` 栈溢出（[PR #39](https://github.com/qzhvscode/compile-principle/pull/39)） | 编译十万行连续并列语句时，默认 `rd` 引擎进程段错误/栈溢出崩溃，`ll1` 正常 | `statement_tail()` 每遇一个 `;` 便递归调用自身，十万级深度耗尽 OS 默认调用栈 | 改为显式循环迭代消费分号与语句，保存各层入口信息后逆序发出配对 `Exit` 事件 | 新增十万条并列语句事件完整性测试，且百万行基准 `rd` 稳定通过 |
| 2 | 忽略函数返回值导致栈槽覆写（[PR #42](https://github.com/qzhvscode/compile-principle/pull/42)） | C− 或扩展 `.ir` 中调用带返回值函数但丢弃其结果时，后续局部变量值被错误覆盖 | 后端对 `res = None` 的 `Call` 未预留并清理 `B−1` 返回值槽，导致被调过程 `RetVal` 写坏调用者栈顶变量 | 统一为所有函数调用预留返回值槽，调用返回后若未接收结果则立即弹出释放 | 新增「两次忽略函数返回值后原变量仍为 7」回归，并纳入发布包 `self-check` |
| 3 | 工作台死递归快照占满 4.5 GB 内存（[PR #52](https://github.com/qzhvscode/compile-principle/pull/52)） | 浏览器编译工作台运行死递归程序时，内存迅速飙升至数 GB 导致页面卡死 | `web/js/vm.js` 每执行一步都深拷贝整个运行栈，2 万步深递归累计保存约 2 亿个栈单元（约 4.5 GB） | 增加快照总单元数上限（400 万单元）与深栈绘制截断，超限后仍继续跑完以保留完整输出与总步数 | `web/tests/check_vm.js` 新增死递归内存上限专项断言并入 `web.vm` |
| 4 | 工作台编译在途改输入混用旧程序（[PR #52](https://github.com/qzhvscode/compile-principle/pull/52)） | 在前一次异步编译尚未返回时修改源码或输入并运行，界面偶发执行旧版 P-code | 异步请求缺少序号/失效校验，旧编译回调或旧状态覆盖新编辑后的运行状态 | 引入请求代次校验，源码变更或编译未就绪时强制重新编译后再运行 | 审查时用浏览器手工复测，无自动回归 |
| 5 | 含中文注释时诊断列偏移错位（[PR #52](https://github.com/qzhvscode/compile-principle/pull/52) / [PR #38](https://github.com/qzhvscode/compile-principle/pull/38)） | 源码中出现中文字符（如注释或非法字符）时，工作台高亮与 LSP 标红区域整体右偏 | 编译器 `SourcePos` 按 **UTF-8 字节**计列（1 个汉字占 3 字节），而 JS 字符串与 LSP 按 **UTF-16 码元**计列（占 1 码元） | C++ LSP 新增 `src/lsp/convert.cpp` 双向换算，工作台新增 `web/js/text.js` 字节→下标映射 | `test_lsp.cpp` 用 `a中b🙂c` 逐列双向断言；`check_vm.js` 校验中文偏移映射 |
| 6 | Windows 打包中文日志编码与原子发布保护（[PR #53](https://github.com/qzhvscode/compile-principle/pull/53) / [PR #54](https://github.com/qzhvscode/compile-principle/pull/54)） | Windows CI（cp1252 重定向控制台）打包自检全过后在打印中文成功提示时报 `UnicodeEncodeError`；原流程在解压自检失败时会覆盖旧包 | 重定向管道未强制 UTF-8 编码（#53）；原脚本直接写目标 ZIP 再执行解压校验，失败未隔离旧成品（#54） | **PR #53** 统一改用 UTF-8 写重定向日志；**PR #54** 改为在独立临时目录先解压自检、失败保留旧包、通过后再原子替换成品 | `tests/backend/package_release.py` 覆盖首次失败无成品、重复失败旧包不变、成功替换三场景 |
| 7 | Windows 盘符大小写导致 DAP 断点失效（[PR #54](https://github.com/qzhvscode/compile-principle/pull/54)） | Windows 下编辑器传入 `c:\...` 而启动配置为 `C:\...` 时，VS Code 断点无法命中 | 调试适配器按区分大小写的字符串精确比对源文件路径 | 在 Win32 平台规范化路径并做大小写无关比较，扩展升级至 `1.0.1` | `tests/backend/debug_protocol.py` 新增同路径不同大小写与不同源文件双断点测试 |

此外，在研发中期还闭环了「`call` 令调用者局部量失效（PR #19，`opt/call_kills_caller_local`）」「32 位回绕下课件例 10.10 归纳变量删除溢出（PR #29，`opt/iv_overflow`）」「OPG 初版未真实查优先表（Issue #20）」与「SLR 初版遇错即停（PR #28）」等关键算法缺陷，均已沉淀为永久回归用例。

---

## 可复现命令

```sh
ctest --test-dir build --output-on-failure
python3 tests/run_cases.py --pl0 <pl0> --coverage
python3 oracle/check_cases.py <pl0>
python3 tools/cross_engine_check.py --pl0 <pl0>
python3 tools/opt/gain_table.py <pl0>
node web/tests/check_vm.js <pl0> --levels=0,1,2
```
