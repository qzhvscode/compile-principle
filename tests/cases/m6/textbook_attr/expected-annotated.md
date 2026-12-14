# 课件 S19–S24 手写属性轨迹

声明列表从帧偏移 3 起，每次声明占一个槽。表内保留乘法和加法的 `place`、`inh` 以及声明列表的 `offset`，边按属性求值顺序列出。操作符和词法属性作为输入另在完整图内展示。

```text
VarItem(a).offset = 3
VarTail(, b, c).offset = 4
VarItem(b).offset = 4
VarTail(, c).offset = 5
VarItem(c).offset = 5
VarTail(ε).offset = 6
Factor(3).place = 3
MulTail(* 5).inh = 3
Factor(5).place = 5
@multiplicative.place = t0
MulTail(ε).inh = t0
MulTail(ε).place = t0
MulTail(* 5).place = t0
Term(3 * 5).place = t0
@apply_sign.place = t0
AddTail(+ 4).inh = t0
Factor(4).place = 4
MulTail(ε).inh = 4
MulTail(ε).place = 4
Term(4).place = 4
@additive.place = t1
AddTail(ε).inh = t1
AddTail(ε).place = t1
AddTail(+ 4).place = t1
Exp(3 * 5 + 4).place = t1

VarItem(a).offset = 3 -> VarTail(, b, c).offset = 4
VarTail(, b, c).offset = 4 -> VarItem(b).offset = 4
VarItem(b).offset = 4 -> VarTail(, c).offset = 5
VarTail(, c).offset = 5 -> VarItem(c).offset = 5
VarItem(c).offset = 5 -> VarTail(ε).offset = 6
Factor(3).place = 3 -> MulTail(* 5).inh = 3
MulTail(* 5).inh = 3 -> @multiplicative.place = t0
Factor(5).place = 5 -> @multiplicative.place = t0
@multiplicative.place = t0 -> MulTail(ε).inh = t0
MulTail(ε).inh = t0 -> MulTail(ε).place = t0
MulTail(ε).place = t0 -> MulTail(* 5).place = t0
MulTail(* 5).place = t0 -> Term(3 * 5).place = t0
Term(3 * 5).place = t0 -> @apply_sign.place = t0
@apply_sign.place = t0 -> AddTail(+ 4).inh = t0
Factor(4).place = 4 -> MulTail(ε).inh = 4
MulTail(ε).inh = 4 -> MulTail(ε).place = 4
MulTail(ε).place = 4 -> Term(4).place = 4
AddTail(+ 4).inh = t0 -> @additive.place = t1
Term(4).place = 4 -> @additive.place = t1
@additive.place = t1 -> AddTail(ε).inh = t1
AddTail(ε).inh = t1 -> AddTail(ε).place = t1
AddTail(ε).place = t1 -> AddTail(+ 4).place = t1
AddTail(+ 4).place = t1 -> Exp(3 * 5 + 4).place = t1
```

乘法先得到 t0，加法从加法尾的 `inh` 取 t0，结合右项 4 得到 t1。a、b、c 实际占用偏移 3、4、5，空变量尾保留下一可用偏移 6。
