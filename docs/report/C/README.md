# 刘通良的 C 部分（代码优化与正确性验证）

报告第 8 章（代码优化）、第 9 章（正确性验证）由 C 起草，写在本目录。

| 材料 | 内容 | 重新生成 |
|---|---|---|
| [优化收益表](evidence/opt-gain.md) | 全部用例在 -O0/-O1/-O2 下的四元式条数、P-code 条数、执行步数、乘除次数、各 pass 生效情况，以及无收益和变差的用例（合规 C20） | `python tools/opt/gain_table.py --pl0 <pl0 可执行文件>` |
| [逐组输入数据](evidence/opt-gain.csv) | 收益表的原始数据，每组输入一行，可直接画图 | 同上 |

优化器的实现与安全规则见 [`src/opt/README.md`](../../../src/opt/README.md)，参考解释器与三方差分见 [`oracle/README.md`](../../../oracle/README.md)。
