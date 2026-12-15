# PL/0 语法图（铁路图）索引

由 `pl0 grammar --railroad` 从内嵌严格文法自动生成（共 35 个非终结符，核心构型汇总见 [overview.svg](overview.svg)）。

| 编号 | 非终结符 | EBNF 还原形式 | 折叠辅助规则 | 文件 |
|---:|---|---|---|---|
| 1 | `Prog` | `'program' IDENT ';' Block EOF` | — | [Prog.svg](Prog.svg) |
| 2 | `Block` | `[ 'const' ConstItem { ',' ConstItem } ] [ 'var' IDENT { ',' IDENT } ] [ ProcItem { ';' ProcItem } ] Body` | `ConstOpt`, `ConstTail`, `VarOpt`, `VarItem`, `VarTail`, `ProcOpt`, `ProcTail` | [Block.svg](Block.svg) |
| 3 | `ConstOpt` | `[ 'const' ConstItem { ',' ConstItem } ]` | `ConstTail` | [ConstOpt.svg](ConstOpt.svg) |
| 4 | `ConstItem` | `IDENT ':=' INTEGER` | — | [ConstItem.svg](ConstItem.svg) |
| 5 | `ConstTail` | `{ ',' ConstItem }` | — | [ConstTail.svg](ConstTail.svg) |
| 6 | `VarOpt` | `[ 'var' IDENT { ',' IDENT } ]` | `VarItem`, `VarTail` | [VarOpt.svg](VarOpt.svg) |
| 7 | `VarItem` | `IDENT` | — | [VarItem.svg](VarItem.svg) |
| 8 | `VarTail` | `{ ',' IDENT }` | `VarItem` | [VarTail.svg](VarTail.svg) |
| 9 | `ProcOpt` | `[ ProcItem { ';' ProcItem } ]` | `ProcTail` | [ProcOpt.svg](ProcOpt.svg) |
| 10 | `ProcItem` | `'procedure' IDENT '(' [ IDENT { ',' IDENT } ] ')' ';' Block` | `FormalOpt`, `FormalItem`, `FormalTail` | [ProcItem.svg](ProcItem.svg) |
| 11 | `ProcTail` | `{ ';' ProcItem }` | — | [ProcTail.svg](ProcTail.svg) |
| 12 | `FormalOpt` | `[ IDENT { ',' IDENT } ]` | `FormalItem`, `FormalTail` | [FormalOpt.svg](FormalOpt.svg) |
| 13 | `FormalItem` | `IDENT` | — | [FormalItem.svg](FormalItem.svg) |
| 14 | `FormalTail` | `{ ',' IDENT }` | `FormalItem` | [FormalTail.svg](FormalTail.svg) |
| 15 | `Body` | `'begin' Statement { ';' Statement } 'end'` | `StatementTail` | [Body.svg](Body.svg) |
| 16 | `StatementTail` | `{ ';' Statement }` | — | [StatementTail.svg](StatementTail.svg) |
| 17 | `Statement` | `IDENT ':=' Exp \| 'if' Condition 'then' Statement [ 'else' Statement ] \| 'while' Condition 'do' Statement \| 'call' IDENT [ '(' Exp { ',' Exp } ')' ] \| Body \| 'read' '(' IDENT { ',' IDENT } ')' \| 'write' '(' Exp { ',' Exp } ')'` | `ElseOpt`, `ActualOpt`, `ActualItem`, `ActualTail`, `ReadItem`, `ReadTail`, `WriteItem`, `WriteTail` | [Statement.svg](Statement.svg) |
| 18 | `ElseOpt` | `[ 'else' Statement ]` | — | [ElseOpt.svg](ElseOpt.svg) |
| 19 | `ActualOpt` | `[ '(' Exp { ',' Exp } ')' ]` | `ActualItem`, `ActualTail` | [ActualOpt.svg](ActualOpt.svg) |
| 20 | `ActualItem` | `Exp` | — | [ActualItem.svg](ActualItem.svg) |
| 21 | `ActualTail` | `{ ',' Exp }` | `ActualItem` | [ActualTail.svg](ActualTail.svg) |
| 22 | `ReadItem` | `IDENT` | — | [ReadItem.svg](ReadItem.svg) |
| 23 | `ReadTail` | `{ ',' IDENT }` | `ReadItem` | [ReadTail.svg](ReadTail.svg) |
| 24 | `WriteItem` | `Exp` | — | [WriteItem.svg](WriteItem.svg) |
| 25 | `WriteTail` | `{ ',' Exp }` | `WriteItem` | [WriteTail.svg](WriteTail.svg) |
| 26 | `Condition` | `Exp RelOp Exp \| 'odd' Exp` | — | [Condition.svg](Condition.svg) |
| 27 | `RelOp` | `'=' \| '<>' \| '<' \| '<=' \| '>' \| '>='` | — | [RelOp.svg](RelOp.svg) |
| 28 | `Exp` | `[ '+' \| '-' ] Term { AddOp Term }` | `SignOpt`, `AddTail` | [Exp.svg](Exp.svg) |
| 29 | `SignOpt` | `[ '+' \| '-' ]` | — | [SignOpt.svg](SignOpt.svg) |
| 30 | `AddTail` | `{ AddOp Term }` | — | [AddTail.svg](AddTail.svg) |
| 31 | `AddOp` | `'+' \| '-'` | — | [AddOp.svg](AddOp.svg) |
| 32 | `Term` | `Factor { MulOp Factor }` | `MulTail` | [Term.svg](Term.svg) |
| 33 | `MulTail` | `{ MulOp Factor }` | — | [MulTail.svg](MulTail.svg) |
| 34 | `MulOp` | `'*' \| '/'` | — | [MulOp.svg](MulOp.svg) |
| 35 | `Factor` | `IDENT \| INTEGER \| '(' Exp ')'` | — | [Factor.svg](Factor.svg) |
