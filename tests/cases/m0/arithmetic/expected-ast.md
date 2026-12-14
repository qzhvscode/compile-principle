# 算术样例手写 AST

```text
Program
  Name arithmetic [s0]
  Block
    Var
      Name x [s1]
    Compound
      Assign
        Name x [s1]
        Number 1
      Write
        Binary +
          Name x [s1]
          Binary *
            Number 2
            Number 3
```
