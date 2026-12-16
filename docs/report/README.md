# 课程设计报告

> 统稿：B 钱梓恒。模板：[docs/course/课程设计报告模板.doc](../course/课程设计报告模板.doc)。章节规划见实现方案 §14。

各章由负责人写在本目录对应的 `A/`、`B/`、`C/`、`D/` 子目录下，Markdown 起草，最后按模板排版成 Word 并打印一份。子目录说明见 [A/README.md](A/README.md)、[B/README.md](B/README.md)、[C/README.md](C/README.md)、[D/README.md](D/README.md)。

| 章 | 内容 | 负责人 | 文件 | 状态 |
|---|---|---|---|---|
| 1 | 课程设计任务、合规矩阵、分工与贡献表 | B | [B/01-task.md](B/01-task.md) | 初稿 |
| 2 | PL/0 语言定义、语法图、运行语义、扩展与 C− | B | [B/02-language.md](B/02-language.md)（专题材料：[A/06-cminus.md](A/06-cminus.md)） | 初稿 |
| 3 | 系统设计：结构图、事件流与溯源、模块接口、运行流程 | B | [B/03-design.md](B/03-design.md) | 初稿 |
| 4 | 词法分析 | A | [A/04-lexer.md](A/04-lexer.md) | 初稿 |
| 5 | 语法分析：文法变换、分析表、四引擎对拍、错误修复 | A | [A/05-parser.md](A/05-parser.md)（专题材料：[A/06-cminus.md](A/06-cminus.md)、[A/09-incremental.md](A/09-incremental.md)） | 初稿 |
| 6 | 语义分析与符号表、说明—引用表、属性文法 | B | [B/06-semantic.md](B/06-semantic.md) | 初稿 |
| 7 | 中间代码与回填 | B | [B/07-ir.md](B/07-ir.md) | 初稿 |
| 8 | 代码优化 | C | [C/08-opt.md](C/08-opt.md) | 初稿 |
| 9 | 正确性验证 | C | [C/09-verify.md](C/09-verify.md) | 初稿 |
| 10 | 存储分配与目标代码 | D | [D/10-codegen.md](D/10-codegen.md) | 初稿 |
| 11 | 解释执行与多目标 | D | [D/11-vm.md](D/11-vm.md) | 初稿 |
| 12 | 工具与体验 | 全组 | [B/12-tools.md](B/12-tools.md)（专题材料：[A/07-formatter.md](A/07-formatter.md)、[A/08-lsp.md](A/08-lsp.md)、[D/debug.md](D/debug.md)） | 初稿 |
| 13 | 测试与性能 | 全组 | [B/13-test.md](B/13-test.md)（D 侧测试数据：[D/13-test.md](D/13-test.md)；专题材料：[A/09-incremental.md](A/09-incremental.md)） | 初稿 |
| 14 | 语言与工具对比、文献综述 | 全组 | [B/14-survey.md](B/14-survey.md) | 初稿 |
| 15 | 心得（每人一段）、建议、参考资料 | 全组 | [B/15-summary.md](B/15-summary.md) | 待三位成员填写 |
| 16 | 附录：构建说明、主要函数说明表、关键代码、用例清单 | 全组 | [B/16-appendix.md](B/16-appendix.md) | 初稿 |

### 专题材料（A 侧，保持原文件名）

| 文件 | 归属章节 | 内容 | 状态 |
|---|---|---|---|
| [A/06-cminus.md](A/06-cminus.md) | 第 2、5 章 | C− 词法、文法改写、规范事件与覆盖 | 初稿（专题材料） |
| [A/07-formatter.md](A/07-formatter.md) | 第 12 章 | PL/0 无损源码格式化器：规则、事件树实现与实测 | 初稿（专题材料） |
| [A/08-lsp.md](A/08-lsp.md) | 第 12 章 | PL/0 语言服务器与 VS Code 扩展：协议、UTF-16 换算与实测 | 初稿（专题材料） |
| [A/09-incremental.md](A/09-incremental.md) | 第 5、13 章 | 增量词法/语句级语法分析（Q7）与 Flex/Bison 对照前端（Q2） | 初稿（专题材料） |

图表一律由程序生成（独创点⑫），放在 `figures/`，不要手工截图后再改代码。
