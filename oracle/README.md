# oracle：参考解释器与验证工具（Python 3，负责人 C：刘通良）

**方案出处**：实现方案 §12.2；分工 §3-C

| 子模块 | 内容 | 里程碑 |
|---|---|---|
| `pl0ref/` | 直接解释 PL/0 **源程序**的参考解释器，不复用任何 C++ 代码，作为标准答案 | M1（表达式）→ M2（完成） |
| 差分测试 | Python / VM -O0 / VM -O2 / WebAssembly 四方比对 | M6 |
| 随机程序生成（B 负责）| 保证终止、无未定义行为，固定种子可复现 | M4 |
| 约简 | Delta Debugging 自动缩小失败用例 | M6 |
| Z3 翻译确认 | 每个优化 pass 的变换前后等价证明 | M4 |

运行：`python -m oracle.pl0ref <file.pl0>`（在仓库根目录执行）。依赖写在 `requirements.txt`。

## 参考解释器 `pl0ref/`（已完成严格模式）

```sh
python -m oracle.pl0ref examples/fact.pl0 --input=5     # 输出 120；不给 --input 则读标准输入
python -m oracle.pl0ref run prog.pl0 -O2                # 与 pl0 run 同样的写法，C++ 选项被忽略
python -m oracle.pl0ref prog.pl0 --ext=comment          # 开启 {…}、(*…*)、// 注释
```

输出格式与 `pl0 run` 一致：每个 `write` 的值一行；诊断写标准错误，形如 `source 3:11 warning E3007  …`；运行时错误为 `pl0ref: E5000 line=3 除数为零`。编译错误或运行时错误时退出码为 1。

| 文件 | 内容 |
|---|---|
| `lexer.py` | 严格模式词法，E1001–E1004 |
| `parser.py` | 递归下降语法分析（遇到第一个语法错误即停止），名字按最近嵌套作用域解析，S01–S09 静态检查 |
| `interpreter.py` | 树遍历执行：静态链取非局部变量、32 位回绕、向零截断除法、局部量入口置零、值参从左到右 |
| `diagnostics.py` | 诊断与运行时错误，编号沿用 `docs/error-codes.md` |

与 C++ 实现不共享任何代码，语义只按 [语言定义 §5](../docs/language-spec.md) 实现。为防止死循环，默认最多执行 1000 万步、过程嵌套 1 万层（`--max-steps`、`--max-depth`），超出报运行时错误。尚未实现 `--compat` 和除注释外的 `--ext` 扩展。

## 用例核对与三方差分 `check_cases.py`

```sh
python oracle/check_cases.py                          # 参考解释器 vs tests/cases 的期望（含 todo 用例）
python oracle/check_cases.py --pl0 build/bin/pl0      # 再与 pl0 run -O0 / -O1 / -O2 比对
```

参考解释器与任何用例的期望不一致，说明解释器或期望写错了，退出码为 1。三方差分只对 active 用例判失败，todo 用例的差异只列出来。两项都已接入 ctest：`oracle.unit`（`oracle/tests/` 的单元测试）和 `oracle.cases`。
