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
2. **内容审查按搭档**：A ↔ B，C ↔ D。改到 `include/pl0/`（契约）时四个人都要看。
3. **GitHub 上点“批准”的人**：GitHub 不允许批准自己开的 PR，而 A 刘有康没有账号、他的代码由 B 钱梓恒（`qzhvscode`）代开 PR，所以：

   | PR 开启人 | 内容 | 内容审查 | GitHub 批准 |
   |---|---|---|---|
   | `qzhvscode` | A 的代码（代推） | B 在导入前和 A 当面核对 | `fox-114514` 或 `YYY0702` |
   | `qzhvscode` | B 自己的代码 | A 线下看（截图/当面） | `fox-114514` 或 `YYY0702` |
   | `fox-114514` | C 的代码 | D | `YYY0702` |
   | `YYY0702` | D 的代码 | C | `fox-114514` |

   `.github/CODEOWNERS` 已按此表自动请求审查人。
4. 合并条件：CI 全绿 + 上表的批准。合并方式用 **Rebase and merge**（不要用 Squash）：它保留每个提交原来的作者，A 的代码在历史里仍记在刘有康名下。合并后删除分支。
5. 审查时看三件事：能不能讲清楚（答辩要用）、有没有测试、有没有破坏别人的接口。
6. 发现别人代码的问题，**开 Issue（缺陷单）给作者修**，不要直接改别人的模块。修复过程本身就是答辩素材。A 的缺陷单由 B 转告。

### 代推：A 刘有康的压缩包怎么进仓库

刘有康没有 GitHub 账号，代码以压缩包发给钱梓恒，由钱梓恒用 [`tools/import_zip.py`](tools/import_zip.py) 导入。提交的**作者**记为刘有康，**提交者**记为钱梓恒，git 两个都保留。

给刘有康的约定：

- 压缩包只放他负责的目录（`src/lex` `src/grammar` `src/parse` `grammar` `web` `vscode`），再加上新增的用例（`tests/cases/…`）、单元测试（`tests/unit/test_*.cpp`）和报告章节；**不要**把整个仓库打包。其他路径的文件脚本会跳过并列出来。
- 在最新版本的基础上改：每次合并后，钱梓恒把最新的 `main` 打包发给他（GitHub 页面 Code → Download ZIP）。
- 附一句提交说明（做了什么、对应哪个合规条目），以及工作日志的内容。

钱梓恒的操作（在仓库根目录）：

```bash
python tools/import_zip.py 刘有康-xxx.zip --who A --dry-run                     # 先看改了哪些文件
python tools/import_zip.py 刘有康-xxx.zip --who A -m "lex: 手写 DFA 词法器 [C03]" --pr   # 导入、提交、推送、开 PR
```

- 脚本从最新的 `origin/main` 新建分支 `a/import-日期-时间`，只在该分支上提交，不碰 `main`。
- 同一个 PR 要改第二版：加 `--branch a/import-…` 指定已有分支，新提交会接在后面。
- 刘有康删掉了自己目录里的文件：加 `--mirror`。压缩包里出现的负责目录会和仓库同步，多出来的文件会被删除。先用 `--dry-run` 确认。
- 确需导入负责范围以外的文件（例如经同意的契约修改）：`--allow 路径`。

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
