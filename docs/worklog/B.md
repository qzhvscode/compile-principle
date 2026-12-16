# 工作日志：B 中端（钱梓恒）

> 每次做完一件事补一行。工时如实记录，报告“开发效率对比”与“心得”直接引用。无计时依据的条目统一写「未记录」，不估填。日期统一按北京时间（UTC+8）口径。
> 缺陷一栏写“发现了什么错、怎么定位、怎么修的”——这是答辩的好素材。

| 日期（UTC+8） | 工时(h) | 内容 | PR / 提交 | 新增行数 | 缺陷与修复 |
|---|---|---|---|---|---|
| 2026-12-14 | 未记录 | T1 M0 契约草案 v1，代 A 推进严格文法与事件契约，整理符号、回填与三个手写例 | PR #3（`ab/contracts-m0`） | | AI 辅助草案编排、编号一致性检查和测试执行。跳转使用函数内四元式下标，保留独立标号种类。 |
| 2026-12-14 | 未记录 | T2 代 A 推进严格模式手写 DFA 与名字表 | PR #6（`a/lex-dfa`） | | AI 辅助实现、核对 EOF 与错误恢复的字节区间、编写并运行单测。 |
| 2026-12-14 | 未记录 | T3 分层符号表、说明—引用对照表与语义检查 | PR #7（`b/sema-symtab`） | | AI 辅助实现、按手算样例核对作用域和层差、编写并运行诊断单测。 |
| 2026-12-14 | 未记录 | T4 四元式构建器、拉链回填与 JSON 账本 | PR #8（`b/ir-core`） | | AI 辅助实现、核对手算四元式、验证回填失败及归档边界。 |
| 2026-12-14 | 未记录 | T5 规范事件翻译器、S07 除零检查与 B→D 实跑 | PR #9（`b/ir-translator`） | | AI 辅助实现与编写对拍、容错和后端实跑单测。 |
| 2026-12-14 | 未记录 | P1 规范事件文本基准、录制器与文法校验器 | PR #10（`b/event-baseline`） | | AI 辅助实现、逐词核验四份基准并运行转译闭环和负例单测。 |
| 2026-12-14 | 未记录 | P2 溯源注册表、JSON 与翻译器接入 | PR #11（`b/explain-prov`） | | AI 辅助实现与编写 DAG 回溯、注册表注入和兼容性单测。 |
| 2026-12-14 | 未记录 | P3 语义层、翻译器与事件工具收尾打磨 | PR #12（`b/sema-ir-polish`） | | AI 辅助梳理 PR #7–#11 遗留打磨项、实现容错与溯源校验加固、迁移 `event_tools` 至 `src/explain/` 并补齐单测。 |
| 2026-12-14 | 未记录 | P4 共享 JSON 工具、符号和引用视图、管线外壳及档位预留 | PR #14（`b/dump-and-pipeline`） | | AI 辅助实现、编写基准对拍与后端实跑测试、生成四份工作台数据基准。 |
| 2026-12-14 | 未记录 | P5 公共解析接口、课件三种 IR 形式、M/N 归约回填对拍与档位视图 | PR #15（`b/ir-forms-bottomup`） | | AI 辅助实现、检查手算基准与回填轨迹、编写回转和实跑单测。 |
| 2026-12-14 | 未记录 | P6 双路径对拍收尾、具体分析树与 AST、带注释分析树与属性图 | PR #16（`b/syntax-attr-views`） | | AI 辅助实现、编写课件手算对照与结构不变式测试、核验档位视图。 |
| 2026-12-14 | 未记录 | P7 属性图节点核对、诊断百科、按位置全链路讲解与 D 下游衔接 | PR #18（`b/explain-query`） | | AI 辅助实现、编写阶乘手算对照与溯源性质测试、核验真实 P-code 和 VM 步。 |
| 2026-12-14 | 未记录 | P8 收尾 PR #18 N1–N5（`ExplainIndex` 复用、结构化失败绑定与下游来源区分），实现 `src/quiz` 11 题型答辩自测出题/判题引擎与 `src/quiz/handcheck` 6 类手算核对及 `CheckerRegistry` 插件扩展点 | PR #22（`b/quiz`） | | AI 辅助实现、编写跨平台确定性快照与独立求解测试、修复 `m3/textbook_s23` 源码名校验与 `fact_recursive` 非四元式表过滤、验证方案 §7.3 阶乘原表及 6 类×≥5 变异与临时量双射反作弊测试。 |
| 2026-12-15 | 未记录 | A5 / C-2 扩展共享四元式契约（`RetVal`/`LoadIdx`/`StoreIdx`/`AddrOf`/`LoadInd`/`StoreInd` 与带结果 `Call`），接入 D 后端 `compile_module`、C 优化器保守策略与 `forms`/`explain` 适配 | PR #35（`b/ir-ext-contract`） | | AI 辅助实现、编写 `test_ir_ext.cpp` 与对拍核验；实现数组帧宽与偏移重叠校验、复用 `RefParam` 映射数组形参，完成局部数组、越界保护、指针传参与递归 `gcd`/`fact` 的 VM 实跑及 `.ir` 逐条对拍。 |
| 2026-12-15 | 未记录 | A5 / C-3 C− 符号表、语义检查（新增 `E3010`–`E3012`）与延迟取值事件翻译器，打通 `compile_module` 与 VM 实跑 `gcd`/`sort` | PR #37（`b/cminus-sema`） | | AI 辅助实现、核对手写四元式与编写语义负例测试；解决 `Expression -> SimpleExpression AssignTail` 零回溯延迟取值、二元运算左操作数及时物化与 `Param` 紧邻 `Call` 约束，完成 `gcd/expected-quads.md`、28 个 `E3001`–`E3012` 语义负例与 `gcd`/`sort`/越界精确行号 VM 验收。 |
| 2026-12-15 | 未记录 | A5 / C-4 打通 `compile_cminus` 管线与 `pl0` 全套 `.cm`/`--lang=cminus` 命令入口，迁移 7 个 C− 用例为 `active` 入 CI，补齐 PR #35 N1 与 PR #37 N1–N4 | PR #40（`ab/cminus-e2e`） | | AI 辅助管线打通、回归脚本协调与端到端测试编写；统一 Token 溯源登记使 `explain --at` 精确回溯 `.cm` 四元式与 P-code 行号，协调 `run_cases`/`oracle`/`gain_table` 并新增 `test_cminus_e2e.cpp` 与 `cminus.cli` 回归。 |
| 2026-12-15 | 未记录 | Item 19 / PR-4 撰写 B 侧五章课程设计正式报告（第 1、2、3、6、7 章）及 `B/README.md`，更新报告总索引状态与链接 | [PR #51](https://github.com/qzhvscode/compile-principle/pull/51)（`docs/b-report-chapters`） | | AI 辅助起草、自动化链接核验与命令行真值采集；在 `main`（`514f0a1`）现场实跑全套 `pl0 dump`/`explain`/`coverage`/`run_cases.py` 获取原样输出，校正运行时错误编号口径（统一 `E5000`）、`pl0 explain` 参数规范与 `Exp.svg` / `tests/cases/cminus/` 真实路径。 |
| 2026-12-16 | 未记录 | U2 收官统稿：基于 `27b9deb` 修正 B 侧报告口径（`01`/`02`/`03`/`06`/`07`）并重生成 `architecture.svg`/`runtime_flow.svg`；撰写全组第 12–16 章正式报告并更新报告总索引；新增函数核验脚本 `tools/report/check_functions.py`（52/52 通过）与确定性 Word 生成脚本 `tools/report/build_docx.py`（双跑 SHA-256 逐字节一致、`--final` 闸门拦截 11 项未填项） | [PR #55](https://github.com/qzhvscode/compile-principle/pull/55)（`docs/final-report-assembly`） | | AI 辅助起草、代码行数统计、函数核验与 Word 排版脚本编写；现场实跑验证 PL/0 常量除零 `E3007`（覆盖 `0`/`(0)`/零值命名常量，不折叠 `1-1` 与 `-0`）与 C− 函数粒度优化跳过（`-O2` 下 `h` 被优化、`g` 与 `main` 跳过，四元式 `23→21`），全量 `ctest` 20/20 通过，Inkscape 300 dpi 光栅化中文清晰无退化。 |
| 2026-12-16 | 未记录 | PR #55 审查闭环与最新模板对齐：落实 Claude 10 项必改与 7 项建议（实跑验证第 12 章 23 个子命令、补齐 macOS 独立补丁与 CTest/手动规模口径、还原 `OpgTable::build`/`judge` 完整源码、升级 `check_functions.py` 支持 16.3 代码逐行校验与 UTF-8 重定向）；按老师最新模板重构 `build_docx.py`（`楷体_GB2312`、原词原序 9 大一级标题 + 1 末尾附录、补入 `D/接口与联调.md` 共 8 份专题附录、动态消除 `D/13-test.md` 重号、横向 A4 函数表、智能断行与 OOXML 规范排序），导出 140 页预览 PDF 实检零空白页 | [PR #55](https://github.com/qzhvscode/compile-principle/pull/55)（`docs/final-report-assembly`） | | AI 辅助脚本重构与逐页校验；修正第 12 章失效示例路径（`exec`/`fix`/`fmt`/`coverage`）并在 `PYTHONIOENCODING=cp1252` 下验证双脚本 exit 0、双跑 `.docx` SHA-256 一致、预览 PDF 封面学号 4 行不折行、目录无重号且代码块无断词。 |
