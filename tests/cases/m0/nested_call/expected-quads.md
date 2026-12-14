# 嵌套调用（手写四元式）

符号依次为主程序 s0、sum s1、outer s2、limit s3、k s4、inner s5、delta s6。sum、limit、delta 分别位于各自帧的偏移 3，k 在 outer 帧偏移 4。inner 的过程体在第 2 层，对 sum 的读写层差为 2。两个调用点与被调过程名的声明层相同，调用层差均为 0。各表独立从 0 编号，输出 6。

| 函数 | 下标 | 四元式 |
|---|---|---|
| 主程序 | 0 | (Enter, s0, -, -) |
| | 1 | (Assign, 1, -, s1) |
| | 2 | (Param, 5, -, -) |
| | 3 | (Call, s2, 1, -) |
| | 4 | (Write, s1, -, -) |
| | 5 | (Ret, -, -, -) |
| outer | 0 | (Enter, s2, -, -) |
| | 1 | (Assign, s3, -, s4) |
| | 2 | (Param, s4, -, -) |
| | 3 | (Call, s5, 1, -) |
| | 4 | (Ret, -, -, -) |
| inner | 0 | (Enter, s5, -, -) |
| | 1 | (Add, s1, s6, t0) |
| | 2 | (Assign, t0, -, s1) |
| | 3 | (Ret, -, -, -) |
