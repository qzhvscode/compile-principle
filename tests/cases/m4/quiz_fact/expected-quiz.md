# 递归阶乘手写自测题

固定 seed 为 1。以下八题从完整候选池按证据定位。选择项的字母因洗牌变化，表内按选项内容核对。四元式编号与 M0 手算表一致，回填序号为自顶向下账本。

| 题型 | 证据 | 手算题与推导 | 答案 |
|---|---|---|---|
| level_diff | fact@7:21 | 递归体处在第 1 层，fact 声明在第 0 层，求静态链层差 | 1 |
| frame_layout | symtab:5:offset | k 是第一个值参，前面有三个连接单元，求帧偏移 | 3 |
| backpatch_target | jump:0#2 | n 大于 max 时跳到直接输出 0 的四元式，求目标 | 4 |
| backpatch_order | order:4#0 | 比较为真链 1，假链 2，then 首条是 3，写出头三条操作 | makelist [1] / makelist [2] / backpatch [1] -> 3 |
| postfix | postfix:4#5 | 先计算 k 减 1，再传值给带一个实参的 fact，写出后缀式 | k 1 - param fact 1 call |
| triples | triples:4#6 | 关系跳转先拆成比较与 jt，递归体下标 5 的减法进入三元式 6 | (-, k, 1) |
| indirect_order | indirect:4 | 递归体的运算不复用表项，关系跳转比四元式多一项，写出表序 | 0 1 2 3 4 5 6 7 8 9 10 11 |
| semantic_rule | diag:E3003:bank | read 为写入，常量不能写，指出对应语义规则 | S03 |
