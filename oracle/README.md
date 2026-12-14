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
