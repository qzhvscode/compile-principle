# 源码格式化（`src/format`）

- **负责人**：A
- **里程碑**：M5

## 接口

- `std::optional<std::string> format_pl0(std::string_view source, std::vector<Diag>& diags);`
  - 用既有 `pl0::lex::Lexer` + `pl0::parse::RecursiveDescentParser` 分析源码，`EventSink` 收集 `Enter`/`Exit`/`Token` 建立语法树，再按文法结构排版。
  - 只做词法与语法分析，不进入语义/翻译阶段；遇到任何词法或语法错误返回 `std::nullopt`，`diags` 按原顺序给出与递归下降一致的诊断（先清空再填充），绝不输出半截格式化结果。
- `int run_fmt_command(const std::vector<std::string>& args);`：`pl0 fmt <file> [--check] [--write]`。
  - 默认把格式化结果写到标准输出（UTF-8、LF，Windows 下也使用二进制写出避免 CRLF 转换）。
  - `--check`：与规范格式逐字节一致时退出 0，否则退出 1；`--write`：以 UTF-8 LF 原地写回文件。
  - 词法/语法错误打印诊断到标准错误并退出 1；参数错误退出 2。

## 排版规则

1. **缩进与行尾**：每层缩进 2 个空格；行尾不留空白；文件末尾有且仅有 1 个 `\n`（LF）；CRLF 输入归一为 LF。
2. **无损原则**：所有单词的 lexeme 原样照抄——标识符大小写、整数原文写法都不变；只重排空白与换行。空行按相邻两词在原文中的行距保留：行距 ≥ 2（即原文至少有一个空行）时，在语句/声明边界最多保留 1 个空行；连续多个空行压成 1 个。
3. **程序与块**：
   - `program 名字;` 独占一行。
   - `const`、`var` 声明各占一行（严格文法声明末尾没有分号）：`const a := 1, b := 2`、`var x, y`；逗号后加一个空格。
   - `procedure 名字(形参列表);` 头独占一行，形参逗号后加一个空格；过程体（含其局部声明与 `begin`/`end`）整体比过程头多缩进一层。
   - `begin`/`end` 与所属结构对齐；顶层程序体 `begin`/`end` 与 `program` 对齐。
   - 每条语句独占一行，语句间的分号紧跟在前一条语句末尾（`end;` 同样贴住 `end`），最后一条语句后没有分号。
4. **控制流**：
   - `if 条件 then` 单独起行；若 `then` 分支是 `begin` 块，`begin` 留在同行（`then begin`），块内语句多缩进一层，`end` 与 `if` 对齐；否则分支另起一行并缩进一层。
   - `else` 另起一行，与对应 `if` 对齐；`else` 后接 `begin` 块时写作 `else begin`（后续同 `then begin`），否则 `else` 单独一行、分支语句缩进一层。
   - `while 条件 do` 同理：后接 `begin` 块写作 `while 条件 do begin`，否则另起一行缩进一层。
   - 单独作为语句的 `begin ... end` 块从当前语句缩进处起行，块内语句缩进一层。
5. **表达式与调用**：
   - 二元算术/关系运算符、`:=` 两侧各 1 个空格；括号内侧不加空格；逗号后 1 个空格。
   - 单目 `+`/`-`（`SignOpt`）与紧邻的操作数之间不加空格：`-x`、`a := -(a + b + 2) * 3`、`+a`。
   - `call f(a, b)`、`read(a, b)`、`write(a, b)` 的括号紧贴关键字/过程名；`odd x` 保留一个空格。
   - `program`/`procedure`/`if`/`while` 等关键字与后续单词之间恰有 1 个空格。

## 实现要点

- `TreeSink` 只处理 `Enter`/`Exit`/`Token`（跳过 `Action`、`Error` 与 EOF 单词）：`Enter` 压栈，`Exit` 弹栈并挂到父节点，`Token` 作为叶子。
- 排版函数按非终结符递归：`format_program`/`format_block` 负责声明与顶层结构，`format_statement` 分派 7 种语句，`emit_exp`/`emit_term`/`emit_factor` 处理右递归的 `AddTail`/`MulTail` 与单目符号（`SignOpt` 在 `Exp` 开头，`AddOp`/`MulOp` 在尾部，因此能区分单目与二元）。
- `Writer` 维护当前行缩进、待定空格和上一单词的原始终止行号：换行时若新行首词与上一词行距 ≥ 2 且允许保留空行，则插入 1 个空行；`else`/`end` 等结构性续行不插入空行。

## 验收与实测

- `tests/unit/test_fmt.cpp`：
  - 3 组手写基准 `tests/cases/fmt/{basic_sections,control_flow,expressions_calls}.{in,out}.txt` 逐字节一致且幂等（输入为压扁单行，期望为人工书写）。
  - 遍历 `tests/cases` 全部 198 个 `.pl0`：167 个合法程序全部幂等；格式化前后 `compile_source` 的 `quad`/`symtab`/`backpatch` 去 `prov` 后 100% 一致，可执行程序交 VM 实跑输出与步数一致；31 个词法/语法错误负例返回 `std::nullopt` 且诊断与递归下降逐项一致。
  - 500 个随机程序（250 普通 + 250 `--shadow`）同样通过幂等、语义与 VM 执行等价。
  - 空行最多保留 1 个、CRLF 归一为 LF、`pl0 fmt --check/--write`/默认 stdout/参数检查均有单测。
- `pl0 fmt --check` 全量统计（198 个用例）：35 个已是规范格式（退出 0），132 个合法程序需要调整（退出 1），31 个词法/语法错误负例报错（退出 1）；`--check` 非 0 共 163 个。
- 回归：`pl0_unit` 237 用例 0 失败；`run_cases` 207/0/0；`oracle` 核对 200 个（跳过 7 个 C−），不一致 0；`cross_engine_check` 198 程序（167 五视图全一致、31 首错一致）不一致 0。
