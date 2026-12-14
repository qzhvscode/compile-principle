# 协作规范

四个人在同一个仓库里写一个编译器，最容易出问题的是：互相覆盖、`main` 编不过、契约被悄悄改掉、最后说不清谁做了什么。下面的规则就是为了避免这几件事。

## 1. 第一次上手

```bash
git clone https://github.com/qzhvscode/compile-principle.git
cd compile-principle
git config user.name  "你的名字"        # 提交历史就是分工证据，请用真实姓名或固定昵称
git config user.email "你的邮箱"
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
```

能看到测试全部通过（`cases` 里的用例显示“待实现”是正常的），环境就没问题。

## 2. 分支与提交

**不要直接往 `main` 推代码**，一律走 Pull Request（PR）。

| 项目 | 规则 | 例子 |
|---|---|---|
| 分支名 | `角色字母/模块-简述`，小写英文和连字符 | `a/lex-dfa`、`b/ir-backpatch`、`c/opt-dag`、`d/vm-ten-instr`、`all/contracts-m0` |
| 提交信息 | `模块: 做了什么`，中文即可；涉及合规条目就加 `[Cxx]` | `lex: 识别 := 与孤立的 : [C03]` |
| 提交粒度 | 一次提交做一件事，能编译、测试能过 | 不要把一周的改动攒成一个提交 |
| 同步 | 开工前 `git pull --rebase origin main`；PR 有冲突就在自己分支上 rebase 解决 | |

模块名用目录名：`lex` `grammar` `parse` `sema` `ir` `explain` `quiz` `opt` `ssa` `egraph` `backend` `vm` `wasm` `llvm` `cminus` `driver` `core` `oracle` `tests` `docs` `ci`。

## 3. Pull Request

1. 推送分支后在 GitHub 上开 PR，按模板填写（会自动出现）。
2. **审查人选搭档**：A ↔ B，C ↔ D。改到 `include/pl0/`（契约）时四个人都要看。
3. 合并条件：CI 全绿 + 搭档批准。用 **Squash and merge**，合并后删除分支。
4. 审查时看三件事：能不能讲清楚（答辩要用）、有没有测试、有没有破坏别人的接口。
5. 发现别人代码的问题，**开 Issue（缺陷单）给作者修**，不要直接改别人的模块。修复过程本身就是答辩素材。

## 4. 目录归属

每个人只改自己负责的目录（见 [README](README.md#分工) 和各目录下的 README.md）。需要改别人的目录时：

- 小改动（修编译错误、加一个接口调用）：在 PR 里 @ 负责人，经其同意；
- 大改动：先开 Issue 讨论。

公共区域：

| 路径 | 规则 |
|---|---|
| `include/pl0/`、`src/core/` | **契约**。改动必须走 [docs/contracts.md 的变更流程](docs/contracts.md#变更流程)，四人同意 |
| `CMakeLists.txt`、`.github/` | D 维护；其他人要改先说 |
| `tests/cases/` | 谁的功能谁加用例；`meta.json` 里写 `owner` |
| `docs/report/` | 各写各的章节，B 统稿 |
| `docs/worklog/` | 每人只写自己的文件 |

## 5. 测试规则

- **新功能必须带测试**：单元测试放 `tests/unit/test_<模块>.cpp`（用 `TEST_CASE` 宏，自动注册），端到端用例放 `tests/cases/`（格式见 [tests/cases/README.md](tests/cases/README.md)）。
- 用例先以 `"status": "todo"` 加入；功能做完、用例通过后改成 `"active"`。`run_cases.py` 会提示“已可通过，可以改成 active 了”。
- **红线**：`active` 用例一旦通过，以后任何 PR 都不能让它失败。带合规编号（C01–C25）的 `active` 用例就是老师要求的证据，最重要。
- 课件里的例子（如课件第 7 章回填例、第 10 章快速排序）原样做成用例，在 `meta.json` 的 `title` 里写课件页码。

## 6. 代码风格

- C++20；格式以仓库根目录的 `.clang-format` 为准（提交前 `clang-format -i 改过的文件`）。
- 命名：类型 `PascalCase`，函数与变量 `snake_case`，常量 `kPascalCase`，全部放在 `namespace pl0` 下。
- 注释用中文。实现课件算法的函数，在注释中标出“课件第 x 章 Sxx”和输入、输出、思想（报告“主要函数说明”要用）。
- 编译警告当错误处理（CI 开了 `-Werror`）。
- 错误编号按段分配：1xxx 词法、2xxx 语法、3xxx 语义、4xxx 优化、5xxx 运行时。新编号先登记到 [docs/error-codes.md](docs/error-codes.md)。

## 7. 工作日志

从第一天起每人在 `docs/worklog/<角色>.md` 记录真实工时、做了什么、遇到的缺陷。报告“开发效率对比”和“心得”都靠它，**不要事后估算**。建议每次合并 PR 时顺手补一行。

## 8. 关于大模型

可以用大模型辅助，但：

- 提交的每一行代码，作者必须能讲清楚——验收时老师会逐人提问；
- 大模型生成的大段代码，在 PR 描述里注明；
- 课件算法的手算核对必须自己做。
