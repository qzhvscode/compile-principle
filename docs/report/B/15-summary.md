# 第 15 章　课程设计心得、建议意见与参考资料

> 负责人：全组（各成员亲自撰写本人心得；钱梓恒负责整理建议意见与参考资料）。
> 对应课程设计报告模板条目：「课程设计心得」「建议和意见」「参考资料」。

---

## 15.1 钱梓恒（B 中端、工程协理与统稿）心得体会

> **【待钱梓恒本人核改确认】**（以下初稿严格依据 [docs/worklog/B.md](../../worklog/B.md) 与主干已合并 PR 记录整理，未虚构工时或个人经历，终稿定稿前须由钱梓恒本人审阅修改并移除本标注。）

在本次编译原理课程设计中，我主要负责 B 侧中端模块（分层符号表与 `xref`、四元式构建与双路拉链回填、多形式 IR、全链路溯源 `ProvRegistry`、答辩自测与手算核对）、第二语言 C− 的语义翻译与端到端打通、部分 A 侧前端与工具模块（手写 DFA、内嵌文法加固、格式化器、LSP、增量分析与 Flex/Bison 对照）的接手推进，以及跨模块评审和全组报告统稿工作。

回顾从 M0 契约草案（PR #3）一路推进到多前端、多目标与本地工作台合龙的全过程，最深刻的三点工程体会如下：

1. **先锁定公共契约，再并行开发，能把联调摩擦降到最低**：项目初期我们没有急于各自写代码，而是先把 `include/pl0/*.hpp` 的种别码顺序、规范事件流（`Enter`/`Exit`/`Token`/`Action`/`Error`）、符号表字段、30 个 `QOp` 操作码以及错误编号段全部写入契约并用 `test_contracts.cpp` 锁定。此后四套语法分析引擎只要输出同一条规范事件流就能直接喂给中端翻译器，第二源语言 C− 也只需输出扩展四元式 `Module` 就能直接复用 D 侧栈式机、Wasm 和 LLVM 后端，大幅减少了后期返工。
2. **「能跑通」与「边界严谨」之间隔着大量易忽略的细节**：在实际实现和评审队友 PR 的过程中，真正暴露问题的往往不是常规算术和阶乘，而是极端边界条件。例如 C− 中 `Expression -> SimpleExpression AssignTail` 要求零回溯延迟取值并保证 `Param` 紧邻 `Call`；LSP 协议采用 UTF-16 码元列而编译器内部采用 UTF-8 字节列，遇到中文注释就会发生高亮错位；在评审 `web/` 工作台（PR #52）时，人工审查与 AI 辅助复测结合，通过构造死递归与中文源码测试共同定位出快照占满内存、编译在途竞态、命令行超长以及诊断列偏移等 4 处隐蔽缺陷；而在核对报告草稿时，现场重跑命令也纠正了「PL/0 仅查字面量 0」和「全部 C− 函数都跳过优化」两处不准确的概括。
3. **一切结论以机器实测与可复现脚本为准**：从 `pl0 check` 对拍手算表、`pl0 grammar --railroad` 与 `tools/report/figures.py` 自动生成逐字节确定的矢量插图，到用脚本校验附录函数表与确定性生成 Word 报告，把原本容易与代码脱节的手工检查全部自动化之后，不仅降低了统稿出错概率，也让我真切体会到编译器既是理论严密的学科，也是高度依赖自动化验证的软件工程实践。

---

## 15.2 刘有康（A 前端）心得体会

> **【待本人填写】**
>
> *请刘有康本人在此处撰写课程设计心得体会（建议结合真实研发经历与遇到的问题，完成后删除本提示框）。*
>
> **客观产出参考（供动笔回顾）**：
> - 主干本人提交共 14 条，覆盖：文法工具（FIRST/FOLLOW/SELECT/LL(1) 表与冲突检测）、四套解析引擎初版（递归下降、LL(1)、SLR(1)、算符优先）、OPG 表驱动重写（Issue #20 复核闭环）、正规式 → NFA → 最小 DFA 与等价性判定、产生式覆盖率（64/69 → 69/69）、代价最小错误修复 `pl0 fix`、随机程序生成与单词级变异初版，以及报告第 4、5 章初稿。详见 [docs/worklog/A.md](../../worklog/A.md)。

---

## 15.3 刘通良（C 优化、验证与编译工作台）心得体会

> **【待本人填写】**
>
> *请刘通良本人在此处撰写课程设计心得体会（建议结合真实研发经历与遇到的问题，完成后删除本提示框）。*
>
> **客观产出参考（供动笔回顾）**：
> - 主干提交共 29 条、已合并 PR 共 11 个（`#4, #19, #21, #23, #24, #29, #31, #41, #45, #50, #52`），覆盖：基本块/CFG/DAG 局部优化与活跃变量分析、`call` 令调用者局部量失效边界修复、必经结点/自然循环/到达定值与代码外提（含课件 S19/S21/S22 反例）、强度削弱与 32 位回绕不溢出归纳变量删除（含发现课件例 10.10 溢出边界与 11 处故意植错检验）、Python 参考解释器与三方差分、81 个端到端用例、优化收益表脚本、本地编译工作台 `web/`（含 JS 解释器逐帧对拍），以及报告第 8、9 章初稿。详见 [docs/worklog/C.md](../../worklog/C.md)。

---

## 15.4 金正扬（D 后端、虚拟机与构建交付）心得体会

> **【待本人填写】**
>
> *请金正扬本人在此处撰写课程设计心得体会（建议结合真实研发经历与遇到的问题，完成后删除本提示框）。*
>
> **客观产出参考（供动笔回顾）**：
> - 主干提交共 23 条（`金正扬` 21 + `YYY0702` 2）、已合并 PR 共 7 个（`#5, #17, #27, #39, #42, #53, #54`），覆盖：P-code 存储分配与目标代码生成、栈式机 VM（静态链/Display 切换、Delta 可逆调试与快照）、WebAssembly（含 λ 提升）与 LLVM IR 多目标后端、DAP 调试适配器与离线回放面板、主 CLI 管线集成、55 个后端运行时用例、修复 `StatementTail` 十万行栈溢出（#39）、修复忽略返回值槽覆写（#42）、统一 C− 运行入口与中文路径打包解压自检（#53）、Windows 盘符大小写断点修复与 `DEMO.cmd` 课堂演示包（#54），以及报告第 10、11、13 章初稿。详见 [docs/worklog/D.md](../../worklog/D.md)。

---

## 15.5 建议和意见

结合本小组在课程设计实践与跨平台协作中的真实体会，提出以下两点教学与工程改进建议：

1. **建议在课程设计任务书中补充标准机测用例包与明确边界语义约定**：大纲 PL/0 方言与常见教材 Wirth PL/0 在 `const`/`var` 末尾是否带分号、程序尾是否带 `.`、空 `begin end` 是否合法、整数溢出与负数整除截断方向（向零 vs 向下）、未初始化变量初值等方面存在细微差异。若能在任务书阶段随大纲一并提供少量公开的边界契约样例（例如 32 位除法截断、悬空 `else` 配对与跨层静态链测试），能帮助各小组更早把精力聚焦于编译核心算法而非猜测语义口径。
2. **建议鼓励自动化验证与可复现报告交付**：本次实践表明，引入跨平台 CI、参考解释器差分测试、程序化自动生成语法图/CFG/属性图，以及将运行数据与脚本绑定后，不仅大幅降低了小组多人联调的沟通成本，也能在答辩现场随时验证报告中的每一张表与每一个数字。建议后续课程继续鼓励采用版本控制、自动化回归和客观实测数据撰写设计报告，同时对选做前沿方向（如 SSA、等价饱和、SMT 验证）给出分层次的验收建议，便于一周课设周期内合理取舍。

---

## 15.6 参考资料

### 一、课程使用教材与大纲指定参考书

1. 陈火旺，刘春林，谭庆平，赵克佳，刘越. 程序设计语言编译原理（第 3 版）. 北京：国防工业出版社，2006.3.（课程使用教材）
2. Alfred V. Aho, Monica S. Lam, Ravi Sethi, Jeffrey D. Ullman 著，赵建华，郑滔，戴新宇等译. 编译原理（第 2 版）. 北京：机械工业出版社，2009.1.（原著：*Compilers: Principles, Techniques, and Tools*, 2nd Edition, Addison-Wesley, 2006）
3. Kenneth C. Louden 著，冯博琴，冯岚等译. 编译原理及实践. 北京：机械工业出版社，2004.2.（原著：*Compiler Construction: Principles and Practice*, PWS Publishing, 1997）
4. 王雷，刘志成，周晶. 编译原理课程设计. 北京：机械工业出版社，2005.3.

### 二、经典与前沿学术文献及技术规范

5. Niklaus Wirth. *Algorithms + Data Structures = Programs*. Englewood Cliffs, NJ: Prentice-Hall, 1976.
6. Ken Thompson. Programming Techniques: Regular Expression Search Algorithm. *Communications of the ACM*, 1968, 11(6): 419–422. DOI: `10.1145/363347.363387`.
7. John E. Hopcroft. An *n* log *n* Algorithm for Minimizing States in a Finite Automaton. In *Theory of Machines and Computations*, Academic Press, 1971: 189–196.
8. Thomas Johnsson. Lambda Lifting: Transforming Programs to Recursive Equations. In *Functional Programming Languages and Computer Architecture (FPCA 1985)*, LNCS 201, Springer, 1985: 190–203.
9. Ron Cytron, Jeanne Ferrante, Barry K. Rosen, Mark N. Wegman, F. Kenneth Zadeck. Efficiently Computing Static Single Assignment Form and the Control Dependence Graph. *ACM Transactions on Programming Languages and Systems (TOPLAS)*, 1991, 13(4): 451–490. DOI: `10.1145/115372.115320`.
10. William M. McKeeman. Differential Testing for Software. *Digital Technical Journal*, 1998, 10(1): 100–107.
11. Chris Lattner, Vikram Adve. LLVM: A Compilation Framework for Lifelong Program Analysis & Transformation. In *Proceedings of the International Symposium on Code Generation and Optimization (CGO 2004)*, 2004: 75–86. DOI: `10.1109/CGO.2004.1281665`.
12. Ross Tate, Michael Stepp, Zachary Tatlock, Sorin Lerner. Equality Saturation: A New Approach to Optimization. In *Proceedings of the 36th Annual ACM SIGPLAN-SIGACT Symposium on Principles of Programming Languages (POPL 2009)*, 2009: 264–276. DOI: `10.1145/1480881.1480915`.
13. Xavier Leroy. Formal Verification of a Realistic Compiler. *Communications of the ACM*, 2009, 52(7): 107–115. DOI: `10.1145/1538788.1538814`.
14. Xuejun Yang, Yang Chen, Eric Eide, John Regehr. Finding and Understanding Bugs in C Compilers. In *Proceedings of the 32nd ACM SIGPLAN Conference on Programming Language Design and Implementation (PLDI 2011)*, 2011: 283–294. DOI: `10.1145/1993498.1993532`.
15. Vu Le, Mehrdad Afshari, Zhendong Su. Compiler Validation via Equivalence Modulo Inputs. In *Proceedings of the 35th ACM SIGPLAN Conference on Programming Language Design and Implementation (PLDI 2014)*, 2014: 216–226. DOI: `10.1145/2594291.2594334`.
16. Andreas Haas, Andreas Rossberg, Derek L. Schuff, Ben L. Titzer, Michael Holman, Dan Gohman, Luke Wagner, Alon Zakai, JF Bastien. Bringing the Web up to Speed with WebAssembly. In *Proceedings of the 38th ACM SIGPLAN Conference on Programming Language Design and Implementation (PLDI 2017)*, 2017: 185–200. DOI: `10.1145/3062341.3062363`.
17. Robert O'Callahan, Chris Jones, Nathan Froyd, Kyle Huey, Albert Noll, Nimrod Partush. Engineering Record and Replay for Deployability. In *2017 USENIX Annual Technical Conference (USENIX ATC 2017)*, 2017: 377–389.
18. Lukas Diekmann, Laurence Tratt. Don't Panic! Better, Fewer, Syntax Errors for LR Parsers. In *34th European Conference on Object-Oriented Programming (ECOOP 2020)*, LIPIcs 166, 2020: 6:1–6:32. DOI: `10.4230/LIPIcs.ECOOP.2020.6`.
19. Max Willsey, Chandrakana Nandi, Yisu Remy Wang, Oliver Flatt, Zachary Tatlock, Pavel Panchekha. egg: Fast and Extensible Equality Saturation. *Proceedings of the ACM on Programming Languages (POPL 2021)*, 2021, 5(POPL), Article 23. DOI: `10.1145/3434304`.
20. Nuno P. Lopes, Juneyoung Lee, Chung-Kil Hur, Zhengyang Liu, John Regehr. Alive2: Bounded Translation Validation for LLVM. In *Proceedings of the 42nd ACM SIGPLAN International Conference on Programming Language Design and Implementation (PLDI 2021)*, 2021: 65–79. DOI: `10.1145/3453483.3454030`.
21. Microsoft. *Language Server Protocol Specification (3.17)* 与 *Debug Adapter Protocol Specification*（开放技术规范）.
