# PL/0 Lens：可解释、可验证、可交互的 PL/0 编译系统

编译原理课程设计 · 第 5 小组

> 让编译的每一步都看得见：从单词到运行时地址，任何一处都能追问“它从哪来、为什么这样”。

完整方案见 [docs/plan/](docs/plan/)：[实现方案](docs/plan/02_课程设计实现方案.md) · [四人分工](docs/plan/03_四人建议分工.md) · [老师要求总结](docs/plan/01_老师录音总结.md)。课程原始材料（大纲、报告模板）在 [docs/course/](docs/course/)。

## 分工

| 角色 | 成员 | GitHub | 负责阶段 | 代码目录 | 内容审查搭档 |
|---|---|---|---|---|---|
| A 前端 | 刘有康 162430329 | `lyk060312` | 词法分析、语法分析 | `src/lex` `src/grammar` `src/parse` `grammar/` `vscode/` | B |
| B 中端 | 钱梓恒 162430311 | `qzhvscode` | 语义分析、中间代码生成；报告统稿 | `src/sema` `src/ir` `src/explain` `src/quiz` | A |
| C 优化 | 刘通良 162430313 | `fox-114514` | 代码优化、正确性验证、在线工作台 | `src/opt` `src/ssa` `src/egraph` `oracle/` `web/` | D |
| D 后端 | 金正扬 162430310 | `YYY0702` | 存储分配、目标代码生成、解释执行；构建与 CI | `src/backend` `src/vm` `src/wasm` `src/llvm` `src/driver` `dap/` | C |

四位成员均可用各自的 GitHub 账号直接提交 PR，A ↔ B、C ↔ D 互审。`tools/import_zip.py` 仍可用于可选的压缩包导入和代推。详见 [CONTRIBUTING §3–§4](CONTRIBUTING.md#3-pull-request)。

公共数据结构在 `include/pl0/`，由四人共同维护，改动必须走[契约变更流程](docs/contracts.md#变更流程)。

## 目录

```
include/pl0/   公共契约：Token、Diag、Event、Symbol、Quad、Instr、Prov（M0 定稿）
src/           编译器核心 libpl0（每个子目录一个模块，README 写明负责人与职责）
  core/          契约实现与模块登记表
  lex/ grammar/ parse/        A
  sema/ ir/ explain/ quiz/    B
  opt/ ssa/ egraph/           C
  backend/ vm/ wasm/ llvm/    D
  cminus/                     C− 第二源语言前端（A 语法 + B 语义）
  driver/                     pl0 命令行
grammar/       文法文件（语法的唯一事实来源）
tests/         unit/ C++ 单元测试 · cases/ 端到端用例 · run_cases.py 用例驱动器
oracle/        Python 参考解释器与验证工具
lsp/ dap/ vscode/ web/        语言服务器、调试器、VS Code 插件、在线工作台（M5）
tools/         报告图表生成、对照前端、发布打包等
examples/      示例程序
docs/          方案、契约、语言定义、错误编号、工作日志、会议纪要、报告
```

## 构建与测试

需要：CMake ≥ 3.20、支持 C++20 的编译器（g++ ≥ 11 / MSVC 2022 / Clang ≥ 14）、Python ≥ 3.8。

```bash
cmake --preset debug          # Windows 上装了 Visual Studio 可用 --preset msvc
cmake --build --preset debug
ctest --preset debug          # 单元测试 + 用例测试 + 合规红线
```

不用预设也可以：

```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

产物在 `build/<预设名>/bin/`：`pl0`（命令行）、`pl0_unit`（单元测试）。

```bash
build/debug/bin/pl0 help                  # 全部子命令（未实现的会标出负责人和里程碑）
build/debug/bin/pl0 doctor                # 环境与各模块进度
build/debug/bin/pl0 run examples/fact.pl0 # 键盘输入 3，输出 6
build/debug/bin/pl0 dump examples/fact.pl0 --what=symtab,xref,quad,backpatch --json -o fact.json
python tests/run_cases.py --coverage      # 合规条目 C01–C25 的用例覆盖情况
```

后端支持从源码、四元式或 P-code 运行。构建后的阶乘示例、VS Code 可逆调试和三目标测试见 [D 后端交付说明](docs/report/D/README.md)。

### 编译工作台（纯浏览器离线版与本地服务版）

- **纯浏览器离线单文件版**：基于 TypeScript + Monaco 0.58.0 + Emscripten 7.0.5（WASM）将完整 `pl0` 编译器内联进单个 HTML 文件，含 11 大教学阶段面板与 `basic`/`advanced` 一键切换，双击即可 `file://` 离线运行：
  ```bash
  cd web && npm ci && npx tsc --noEmit
  cd .. && node web/build.mjs --emsdk <emsdk目录>
  # 生成 web/dist/pl0-workbench.html（也可从 GitHub Actions 的 Web Workbench 产物下载）
  ```
- **本地服务备用版**（无需 Node / Emscripten）：先编译本机 `pl0`，然后运行 `python web/server.py` 打开 `http://127.0.0.1:8000/`。详见 [web/README.md](web/README.md)。

> **MSYS2 用户注意**：请在 **UCRT64** 终端里构建，并安装 UCRT64 版的 CMake：
> `pacman -S mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja`，再用 `cmake -S . -B build -G Ninja`。
> `/usr/bin/cmake`（MSYS 版）与 UCRT64 的 g++ 混用会在链接时失败。

## 怎么提交

先读 [CONTRIBUTING.md](CONTRIBUTING.md)。简要流程：

1. `git switch -c a/lex-dfa`（分支名 = 角色字母 / 模块-简述）
2. 写代码 + 单元测试 + 用例；在 `docs/worklog/` 自己的文件里记工时
3. `git push -u origin a/lex-dfa`，在 GitHub 上开 Pull Request，审查人选搭档
4. CI 全绿 + 搭档批准后合并进 `main`

## 里程碑

| 里程碑 | 出口 |
|---|---|
| M0 契约 | `docs/contracts.md` 四人签字 |
| M1 贯通 | `write(1+2*3)` 输出 7（`tests/cases/m1/write_expr`） |
| M2 **合规底座** | C01–C25 全部有证据，`compliance` 测试全绿，此后是红线 |
| M3 课程算法 | 每个课件算法都能对上：课件页码 ↔ 函数 ↔ 输出 ↔ 手算 |
| M4 前沿扩展 | 每个独创点都有演示和正确性证据 |
| M5 体验 | CLI、LSP、DAP、在线工作台 |
| M6 验证 | 差分、随机、Z3、约简、模糊测试、覆盖率、性能 |
| M7 交付 | 报告打印、发布包、四人彩排 |

进度看 GitHub 的 Milestones 页和 `pl0 doctor`。
