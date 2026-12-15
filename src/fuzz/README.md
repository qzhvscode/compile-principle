# 随机程序与单词级变异

从仓库根目录运行：

~~~sh
pl0 fuzz gen --count=5 --seed=1 --out=DIR
pl0 fuzz check --count=10000 --seed=1 --out=DIR
pl0 fuzz check --count=300 --seed=1 --shadow
pl0 fuzz mutate tests/cases/m0/arithmetic/prog.pl0 --rounds=100000 --seed=1 --chain=2
~~~

默认按仓库根目录相对路径读取 `grammar/pl0.grammar`，文法内嵌将在下一棒解决。
从其他目录运行 `check` 或 `mutate` 时可通过 `--grammar=PATH` 指定文法。

- `gen` 按严格文法生成程序，维护可见作用域、过程形参和非零字面量除数。`--shadow` 允许内层变量遮蔽外层同名变量，常量同理，用于覆盖 E3009。
- `check` 对拍 rd、ll1、slr、opg 的事件流、四元式、符号表与回填记录。JSON 比较忽略 `prov` 字段。有错误诊断或视图不一致时退出非零，`--out` 保存触发问题的源码。
- `mutate` 单次删除、替换、插入一个单词，或交换一对相邻单词。每个变体依次交给四引擎，分别记录异常、含错轮数、错误诊断总数和首个错误码分布。诊断差异保留在输出中。任一编译抛出异常时退出非零。CTest 给两项 fuzz 抽样设置 120 秒上限。

生成器和变异器共享 `src/core/random.hpp` 中的 SplitMix64。单测在四种 CI 工具链上使用同一份 LF 基准。
