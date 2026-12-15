# PL/0 无损源码格式化器

`src/format` 在 A 侧既有前端之上新增 `pl0 fmt <file> [--check] [--write]`。格式化只使用
`pl0::lex::Lexer` 与 `pl0::parse::RecursiveDescentParser`，不进入语义与翻译阶段；任何词法或
语法错误都会返回 `std::nullopt` 并原样给出诊断，不输出半截结果。

## 设计与规则

- **事件树驱动**：`EventSink` 收集 `Enter`/`Exit`/`Token`（忽略 `Action`/`Error`/EOF），
  按文法非终结符建树；排版函数逐规则输出，因此能区分 `SignOpt` 的单目 `+/-` 与
  `AddOp`/`MulOp`/`RelOp` 的二元运算符。
- **无损**：标识符大小写与整数原文逐字节保留；只重新插入缩进、空格与换行。
- **排版**：2 空格缩进；`program`/`const`/`var`/`procedure` 头各占一行；过程体整体缩进
  一层；`begin`/`end` 与所属结构对齐；每条语句独占一行且分号紧跟语句末尾；`then`/`else`/`do`
  后接 `begin` 块时 `begin` 保持同行，否则分支另起一行缩进一层；二元运算符、`:=`、关系
  运算符两侧各 1 个空格，单目符号不加空格，括号内侧不加空格；文件末尾恰有 1 个 LF。
- **空行**：按原文相邻两词的行距判断，在语句/声明边界最多保留 1 个空行，连续多个空行压成 1 个，
  从而保证二次格式化输出不变。
- **CLI**：默认输出到 stdout（UTF-8 LF，Windows 下用二进制模式避免 CRLF 转换）；`--check`
  逐字节比较退出 0/1；`--write` 原地写回；错误诊断写 stderr 并非 0 退出。

## 实测

- `tests/unit/test_fmt.cpp`：3 组手写基准（`tests/cases/fmt/*.in.txt` → `*.out.txt`）逐字节
  一致且幂等；`tests/cases` 全部 198 个 `.pl0` 中 167 个合法程序全部幂等，格式化前后
  `compile_source` 的 `quad`/`symtab`/`backpatch` 去 `prov` 后一致，可执行程序 VM 实跑输出与
  步数一致；31 个词法/语法错误负例返回 `std::nullopt` 且诊断与递归下降逐项一致。另对
  250 普通 + 250 `--shadow` 随机程序验证幂等、语义与执行等价。
- `pl0 fmt --check` 全量统计：198 个 `.pl0` 用例中 35 个已是规范格式（退出 0），132 个合法
  程序需要调整（退出 1），31 个词法/语法错误负例报错（退出 1）。
- 回归：`pl0_unit` 237 用例 0 失败；`run_cases` 207/0/0；`oracle` 核对 200 个（跳过 7 个 C−），
  不一致 0；`cross_engine_check` 198 程序中 167 个五视图全一致、31 个首错一致、不一致 0。
