# 端到端用例

每个用例一个目录：

```
tests/cases/<分组>/<用例名>/
  prog.pl0      源程序
  meta.json     用例描述
```

分组建议：`m1/`（贯通）、`grammar/`（产生式覆盖）、`lex/`、`errors/`（每个错误编号的负例）、`semantic/`、`runtime/`（嵌套、递归、跨层访问）、`opt/`（能做 / 必须拒绝成对）、`classic/`（阶乘、gcd、汉诺塔……）、`courseware/`（课件原例）、`compat/`、`ext/`、`cminus/`。

## meta.json 字段

```json
{
  "title": "一句话说明；课件原例写上页码，如 课件第7章 S79",
  "owner": "A | B | C | D | 全组",
  "milestone": "M2",
  "status": "todo | active",
  "compliance": ["C08", "C09"],
  "expect": "run | compile-error | runtime-error",
  "args": ["-O2", "--parser=slr"],
  "runs": [ { "input": "3", "output": "6" } ],
  "diags": [2003]
}
```

| 字段 | 必填 | 说明 |
|---|---|---|
| `status` | 是 | `todo`：功能还没做，只报告不判失败；`active`：**红线**，失败则 CI 失败 |
| `expect` | 否 | 默认 `run`：退出码 0 且输出逐行相同。`compile-error` / `runtime-error`：退出码非 0，且输出中出现 `diags` 列出的每个 `E编号` |
| `runs` | 否 | 多组输入输出；`input` 原样送进标准输入，`output` 按行比较（忽略行尾空白） |
| `args` | 否 | 追加给 `pl0 run` 的参数 |
| `compliance` | 否 | 本用例为哪些合规条目（C01–C25，见实现方案 §1.1）提供证据 |
| `lang` | 否 | 源语言：`pl0`（默认）或 `cminus`；为 `cminus` 且源文件非 `.cm` 时自动传 `--lang=cminus` |
| `source` | 否 | 源程序文件名，默认 `prog.pl0` |

## 常用命令

```bash
python tests/run_cases.py --pl0 build/debug/bin/pl0                  # 跑全部
python tests/run_cases.py --pl0 build/debug/bin/pl0 -k fact           # 只跑路径含 fact 的
python tests/run_cases.py --pl0 build/debug/bin/pl0 --include-todo    # 看 todo 用例的进度
python tests/run_cases.py --coverage                                  # C01–C25 覆盖表
```
