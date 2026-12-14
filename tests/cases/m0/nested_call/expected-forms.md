# 手算中间形式

符号编号与手算四元式一致。三元式和执行位置从 0 起。

## 逆波兰式

```text
proc 0 level 0
@0: s0 enter
@1: s1 1 :=
@2: 5 param s2 1 call
@4: s1 write
@5: ret
proc 2 level 1
@0: s2 enter
@1: s4 s3 :=
@2: s4 param s5 1 call
@4: ret
proc 5 level 2
@0: s5 enter
@1: s1 s1 s6 + :=
@3: ret
```

## 三元式

```text
proc 0 level 0
(0) (enter, s0, -)
(1) (:=, s1, 1)
(2) (param, 5, -)
(3) (call, s2, 1)
(4) (write, s1, -)
(5) (ret, -, -)
proc 2 level 1
(0) (enter, s2, -)
(1) (:=, s4, s3)
(2) (param, s4, -)
(3) (call, s5, 1)
(4) (ret, -, -)
proc 5 level 2
(0) (enter, s5, -)
(1) (+, s1, s6)
(2) (:=, s1, (1))
(3) (ret, -, -)
```

## 间接三元式

```text
proc 0 level 0
(0) (enter, s0, -)
(1) (:=, s1, 1)
(2) (param, 5, -)
(3) (call, s2, 1)
(4) (write, s1, -)
(5) (ret, -, -)
order: 0 1 2 3 4 5
proc 2 level 1
(0) (enter, s2, -)
(1) (:=, s4, s3)
(2) (param, s4, -)
(3) (call, s5, 1)
(4) (ret, -, -)
order: 0 1 2 3 4
proc 5 level 2
(0) (enter, s5, -)
(1) (+, s1, s6)
(2) (:=, s1, (1))
(3) (ret, -, -)
order: 0 1 2 3
```
