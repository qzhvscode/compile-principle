# 递归阶乘按位置讲解手写基准

沿用 M0 原程序。词法下标按实际单词从 0 起计数，AST 节点按子树完成顺序编号，主程序节点为 48。下列快照使用上而下的回填账本，先登记 fact 的 6 条账本项，再登记主程序的 6 条。

## 11:10，常量 max

```text
位置与单词
11:10 token 52
语法路径
Prog 1:1-13:1
Block 2:1-12:4
Body 9:1-12:4
StatementTail 10:10-11:65
Statement 11:3-11:65
Condition 11:6-11:13
Exp 11:10-11:13
Term 11:10-11:13
Factor 11:10-11:13
AST 路径
48
47
46
45
36
35
符号与引用
s1 max Const 层 0 值 10 声明 2:7-2:10
read 层差 0
四元式与回填
s0 #2 (JGt, s2, 10, 4) direct 回填 6 8
s0 #3 (Jmp, -, -, 6) statement 回填 7 10
s0 #4 (Write, 0, -, -) statement
s0 #5 (Jmp, -, -, 9) statement 回填 9 11
s0 #6 (Param, s2, -, -) statement
s0 #7 (Call, s4, 1, -) statement
s0 #8 (Write, s3, -, -) statement
P-code 与运行
诊断
说明
```

## 7:26，递归实参 k

```text
位置与单词
7:26 token 31
语法路径
Prog 1:1-13:1
Block 2:1-12:4
ProcOpt 4:1-8:6
ProcItem 4:1-8:6
Block 5:3-8:6
Body 5:3-8:6
Statement 6:5-7:48
ElseOpt 7:5-7:48
Statement 7:10-7:48
Body 7:10-7:48
Statement 7:16-7:32
ActualOpt 7:25-7:32
ActualItem 7:26-7:31
Exp 7:26-7:31
Term 7:26-7:27
Factor 7:26-7:27
AST 路径
48
47
31
30
29
28
27
21
20
18
符号与引用
s5 k Param 层 1 偏移 3 声明 4:16-4:17
read 层差 0
四元式与回填
s4 #5 (Sub, s5, 1, t0) direct
s4 #6 (Param, t0, -, -) direct
s4 #7 (Call, s4, 1, -) statement
P-code 与运行
诊断
说明
```

## 7:21，递归调用名 fact

```text
位置与单词
7:21 token 29
语法路径
Prog 1:1-13:1
Block 2:1-12:4
ProcOpt 4:1-8:6
ProcItem 4:1-8:6
Block 5:3-8:6
Body 5:3-8:6
Statement 6:5-7:48
ElseOpt 7:5-7:48
Statement 7:10-7:48
Body 7:10-7:48
Statement 7:16-7:32
AST 路径
48
47
31
30
29
28
27
21
17
符号与引用
s4 fact Proc 层 0 声明 4:11-4:15
call 层差 1
四元式与回填
s4 #5 (Sub, s5, 1, t0) statement
s4 #6 (Param, t0, -, -) direct
s4 #7 (Call, s4, 1, -) direct
P-code 与运行
诊断
说明
```

## 7:20，call 后的空格

```text
位置与单词
7:20 token 28
语法路径
Prog 1:1-13:1
Block 2:1-12:4
ProcOpt 4:1-8:6
ProcItem 4:1-8:6
Block 5:3-8:6
Body 5:3-8:6
Statement 6:5-7:48
ElseOpt 7:5-7:48
Statement 7:10-7:48
Body 7:10-7:48
Statement 7:16-7:32
AST 路径
48
47
31
30
29
28
27
21
符号与引用
四元式与回填
s4 #5 (Sub, s5, 1, t0) statement
s4 #6 (Param, t0, -, -) statement
s4 #7 (Call, s4, 1, -) statement
P-code 与运行
诊断
说明
按左侧最近单词解释
```

## 14:1，超出文件末尾

```text
位置与单词
14:1 token -
语法路径
AST 路径
符号与引用
四元式与回填
P-code 与运行
诊断
说明
```
