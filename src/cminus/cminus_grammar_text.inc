// 由 tools/embed_grammar.py 生成。
R"CMINUS(# C− 给定的 29 条 BNF 经改写后的文法。
# 每行一个候选。BNF 后是原规则.候选号；~ 表示共享前缀，只建立映射，不单独计覆盖。
%start Program
%terminal 'NUM' Integer
%terminal '==' Eq
%terminal '!=' Ne
%terminal '=' Assign

Program -> @program_begin DeclarationList EOF @program_end # BNF 1.1
DeclarationList -> Declaration DeclarationTail # BNF 2.2
DeclarationTail -> Declaration DeclarationTail # BNF 2.1
  | ε # BNF ~2.2
Declaration -> TypeSpec IDENT DeclTail # BNF ~3.1 ~3.2 ~4.1 ~4.2 ~6.1
DeclTail -> VariableTail # BNF 3.1
  | '(' @fun_begin Params ')' @fun_body CompoundStmt @fun_end # BNF 3.2 6.1
TypeSpec -> 'int' # BNF 5.1
  | 'void' # BNF 5.2
VariableTail -> ';' @var_decl # BNF 4.1
  | '[' NUM ']' ';' @array_decl # BNF 4.2
Params -> 'void' VoidTail # BNF ~7.1 ~7.2
  | 'int' IDENT ArrayMark ParamTail # BNF 7.1 8.2 ~9.1 ~9.2
VoidTail -> ε # BNF 7.2
  | IDENT ArrayMark ParamTail # BNF 7.1 8.2 ~9.1 ~9.2
ArrayMark -> '[' ']' @param_array # BNF 9.2
  | @param # BNF 9.1
ParamTail -> ',' Param ParamTail # BNF 8.1
  | ε # BNF ~8.2
Param -> TypeSpec IDENT ArrayMark # BNF ~9.1 ~9.2
CompoundStmt -> '{' @block_begin LocalDeclarations StatementList '}' @block_end # BNF 10.1
LocalDeclarations -> LocalDeclaration LocalDeclarations # BNF 11.1
  | ε # BNF 11.2
LocalDeclaration -> TypeSpec IDENT VariableTail # BNF ~4.1 ~4.2
StatementList -> Statement StatementList # BNF 12.1
  | ε # BNF 12.2
Statement -> ExpressionStmt # BNF 13.1
  | CompoundStmt # BNF 13.2
  | SelectionStmt # BNF 13.3
  | IterationStmt # BNF 13.4
  | ReturnStmt # BNF 13.5
ExpressionStmt -> Expression ';' @expr_stmt # BNF 14.1
  | ';' # BNF 14.2
SelectionStmt -> 'if' '(' Expression ')' @if_then Statement ElseOpt @if_end # BNF ~15.1 ~15.2
ElseOpt -> 'else' @if_else Statement # BNF 15.2
  | ε # BNF 15.1
IterationStmt -> 'while' @while_head '(' Expression ')' @while_do Statement @while_end # BNF 16.1
ReturnStmt -> 'return' ReturnTail # BNF ~17.1 ~17.2
ReturnTail -> ';' @return_void # BNF 17.1
  | Expression ';' @return_value # BNF 17.2
Expression -> SimpleExpression AssignTail # BNF ~18.1 ~18.2
AssignTail -> '=' Expression @assign # BNF 18.1
  | ε # BNF 18.2
SimpleExpression -> AdditiveExpression CompareTail # BNF ~20.1 ~20.2
CompareTail -> RelOp AdditiveExpression @compare # BNF 20.1
  | ε # BNF 20.2
RelOp -> '<=' # BNF 21.1
  | '<' # BNF 21.2
  | '>' # BNF 21.3
  | '>=' # BNF 21.4
  | '==' # BNF 21.5
  | '!=' # BNF 21.6
AdditiveExpression -> Term AddTail # BNF 22.2
AddTail -> AddOp Term @additive AddTail # BNF 22.1
  | ε # BNF ~22.2
AddOp -> '+' # BNF 23.1
  | '-' # BNF 23.2
Term -> Factor MulTail # BNF 24.2
MulTail -> MulOp Factor @multiplicative MulTail # BNF 24.1
  | ε # BNF ~24.2
MulOp -> '*' # BNF 25.1
  | '/' # BNF 25.2
Factor -> IDENT FactorTail # BNF ~26.2 ~26.3
  | NUM @load_num # BNF 26.4
  | '(' Expression ')' # BNF 26.1
FactorTail -> '(' Args ')' @call # BNF 26.3 27.1
  | '[' Expression ']' @load_elem # BNF 19.2 26.2
  | @load_var # BNF 19.1 26.2
Args -> ArgList # BNF 28.1
  | ε # BNF 28.2
ArgList -> Arg ArgTail # BNF 29.2
ArgTail -> ',' Arg ArgTail # BNF 29.1
  | ε # BNF ~29.2
Arg -> Expression @argument # BNF ~29.1 ~29.2
)CMINUS"
