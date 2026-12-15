// 由 tools/embed_grammar.py 生成。
R"PL0GRAMMAR(# PL/0 strict grammar, draft v1. See README.md for notation.
%start Prog

Prog -> 'program' IDENT @program_begin ';' Block EOF @program_end
Block -> ConstOpt VarOpt ProcOpt @block_ready Body
ConstOpt -> 'const' ConstItem ConstTail | ε
ConstItem -> IDENT ':=' INTEGER @declare_const
ConstTail -> ',' ConstItem ConstTail | ε
VarOpt -> 'var' VarItem VarTail | ε
VarItem -> IDENT @declare_var
VarTail -> ',' VarItem VarTail | ε
ProcOpt -> ProcItem ProcTail | ε
ProcItem -> 'procedure' IDENT @proc_begin '(' FormalOpt ')' ';' Block @proc_end
ProcTail -> ';' ProcItem ProcTail | ε
FormalOpt -> FormalItem FormalTail | ε
FormalItem -> IDENT @declare_param
FormalTail -> ',' FormalItem FormalTail | ε
Body -> 'begin' Statement StatementTail 'end'
StatementTail -> ';' Statement StatementTail | ε
Statement -> IDENT ':=' Exp @assign
           | 'if' Condition 'then' @if_then Statement ElseOpt @if_end
           | 'while' @while_head Condition 'do' @while_do Statement @while_end
           | 'call' IDENT ActualOpt @call
           | Body
           | 'read' '(' ReadItem ReadTail ')'
           | 'write' '(' WriteItem WriteTail ')'
ElseOpt -> 'else' @if_else Statement | ε
ActualOpt -> '(' ActualItem ActualTail ')' | ε
ActualItem -> Exp @argument
ActualTail -> ',' ActualItem ActualTail | ε
ReadItem -> IDENT @read
ReadTail -> ',' ReadItem ReadTail | ε
WriteItem -> Exp @write
WriteTail -> ',' WriteItem WriteTail | ε
Condition -> Exp RelOp Exp @compare | 'odd' Exp @test_odd
RelOp -> '=' | '<>' | '<' | '<=' | '>' | '>='
Exp -> SignOpt Term @apply_sign AddTail
SignOpt -> '+' | '-' | ε
AddTail -> AddOp Term @additive AddTail | ε
AddOp -> '+' | '-'
Term -> Factor MulTail
MulTail -> MulOp Factor @multiplicative MulTail | ε
MulOp -> '*' | '/'
Factor -> IDENT @load_name | INTEGER @load_integer | '(' Exp ')'
)PL0GRAMMAR"
