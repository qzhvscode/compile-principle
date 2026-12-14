# 工作日志：A 前端（刘有康）

> 每次做完一件事补一行。工时如实记录，报告“开发效率对比”与“心得”直接引用。
> 缺陷一栏写“发现了什么错、怎么定位、怎么修的”——这是答辩的好素材。

| 日期 | 工时(h) | 内容 | PR / 提交 | 新增行数 | 缺陷与修复 |
|---|---|---|---|---|---|
| 2026-12-14 | 3.0 | a/rd-parser：递归下降引擎接上主线，实现 `pl0::ParserEngine`，按 `grammar/pl0.grammar` 发规范事件 | a/rd-parser | 约 900 | 写测试时连续三次把「文法语义」当成「自己的实现」：①过程声明必须在过程体**之前**（`Block = ConstOpt VarOpt ProcOpt Body`）；②`Body` 的 `Statement` 是必需的，空的 `begin/end` 不合法；③嵌套过程只在**声明它的那一层**可见，主程序看不见。两份引擎报同样的错，说明是文法语义不是实现问题，改的是测试预期。 |

## 备注

- 2026-12-14 起，本分支从主线 `main` 拉出（`a/<主题>`），通过 PR 合入。
  主线之外的旧开发线（`master` 分支）按主审要求保留为参考底稿，不再推送。
- 提交署名已改为 `刘有康 <368767101+lyk060312@users.noreply.github.com>`。
- 本机原先缺 CMake，已通过 `pip install cmake`（4.5.1）与 Ninja 补齐；
  主线 `cmake -G Ninja -S . -B build/ninja && cmake --build build/ninja` 可正常编译，
  `ctest --test-dir build/ninja` 8 项全绿。
- 远端走 `ssh://git@ssh.github.com/...`（443 端口）：本机到 `github.com:22` 不通，
  443 通。凭据本身是好的。
