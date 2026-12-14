# 分支循环手写 AST

```text
Program
  Name branchloop [s0]
  Block
    Var
      Name x [s1]
    Compound
      Assign
        Name x [s1]
        Number 0
      While
        Compare <
          Name x [s1]
          Number 3
        Compound
          If
            Odd
              Name x [s1]
            Write
              Name x [s1]
            Write
              Number 0
          Assign
            Name x [s1]
            Binary +
              Name x [s1]
              Number 1
```
