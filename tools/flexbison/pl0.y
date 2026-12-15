/* tools/flexbison/pl0.y —— 严格按 grammar/pl0.grammar 逐条转写的 Bison 对照文法。
 * 只做接受/拒绝判定，语义动作在 src/ir 中实现；规则编号与原文件一致。 */
%code requires {
#include <stdio.h>
typedef struct {
  char text[512];
  long long value;
  int line;
  int col;
  int offset;
} Pl0TokenRecord;
extern Pl0TokenRecord pl0_token_record;
extern int pl0_lex_error_line;
extern int pl0_parse_error_line;
}

%{
#include <stdio.h>
int pl0_parse_error_line = 0;
void yyerror(const char *message) {
  (void)message;
  if (pl0_parse_error_line == 0) pl0_parse_error_line = pl0_token_record.line;
}
extern int yylex(void);
%}

%token KW_PROGRAM KW_CONST KW_VAR KW_PROCEDURE KW_BEGIN KW_END KW_IF KW_THEN KW_ELSE
%token KW_WHILE KW_DO KW_CALL KW_READ KW_WRITE KW_ODD
%token IDENT INTEGER ASSIGN PLUS MINUS STAR SLASH EQ NE LT LE GT GE
%token LPAREN RPAREN COMMA SEMICOLON

/* 悬空 else：Bison 默认在 ElseOpt -> ε 与 'else' 之间选择移进，等价于
 * 「else 归最近的 then」；整张文法只有这一处冲突。 */
%expect 1
%start Prog

%%

/* rule 1 */  Prog: KW_PROGRAM IDENT SEMICOLON Block ;

/* rule 2 */  Block: ConstOpt VarOpt ProcOpt Body ;

/* rule 3 */  ConstOpt: KW_CONST ConstItem ConstTail ;
/* rule 4 */  ConstOpt: /* ε */ ;

/* rule 5 */  ConstItem: IDENT ASSIGN INTEGER ;

/* rule 6 */  ConstTail: COMMA ConstItem ConstTail ;
/* rule 7 */  ConstTail: /* ε */ ;

/* rule 8 */  VarOpt: KW_VAR VarItem VarTail ;
/* rule 9 */  VarOpt: /* ε */ ;

/* rule 10 */ VarItem: IDENT ;

/* rule 11 */ VarTail: COMMA VarItem VarTail ;
/* rule 12 */ VarTail: /* ε */ ;

/* rule 13 */ ProcOpt: ProcItem ProcTail ;
/* rule 14 */ ProcOpt: /* ε */ ;

/* rule 15 */ ProcItem: KW_PROCEDURE IDENT LPAREN FormalOpt RPAREN SEMICOLON Block ;

/* rule 16 */ ProcTail: SEMICOLON ProcItem ProcTail ;
/* rule 17 */ ProcTail: /* ε */ ;

/* rule 18 */ FormalOpt: FormalItem FormalTail ;
/* rule 19 */ FormalOpt: /* ε */ ;

/* rule 20 */ FormalItem: IDENT ;

/* rule 21 */ FormalTail: COMMA FormalItem FormalTail ;
/* rule 22 */ FormalTail: /* ε */ ;

/* rule 23 */ Body: KW_BEGIN Statement StatementTail KW_END ;

/* rule 24 */ StatementTail: SEMICOLON Statement StatementTail ;
/* rule 25 */ StatementTail: /* ε */ ;

/* rule 26 */ Statement: IDENT ASSIGN Exp ;
/* rule 27 */ Statement: KW_IF Condition KW_THEN Statement ElseOpt ;
/* rule 28 */ Statement: KW_WHILE Condition KW_DO Statement ;
/* rule 29 */ Statement: KW_CALL IDENT ActualOpt ;
/* rule 30 */ Statement: Body ;
/* rule 31 */ Statement: KW_READ LPAREN ReadItem ReadTail RPAREN ;
/* rule 32 */ Statement: KW_WRITE LPAREN WriteItem WriteTail RPAREN ;

/* rule 33 */ ElseOpt: KW_ELSE Statement ;
/* rule 34 */ ElseOpt: /* ε */ ;

/* rule 35 */ ActualOpt: LPAREN ActualItem ActualTail RPAREN ;
/* rule 36 */ ActualOpt: /* ε */ ;

/* rule 37 */ ActualItem: Exp ;

/* rule 38 */ ActualTail: COMMA ActualItem ActualTail ;
/* rule 39 */ ActualTail: /* ε */ ;

/* rule 40 */ ReadItem: IDENT ;

/* rule 41 */ ReadTail: COMMA ReadItem ReadTail ;
/* rule 42 */ ReadTail: /* ε */ ;

/* rule 43 */ WriteItem: Exp ;

/* rule 44 */ WriteTail: COMMA WriteItem WriteTail ;
/* rule 45 */ WriteTail: /* ε */ ;

/* rule 46 */ Condition: Exp RelOp Exp ;
/* rule 47 */ Condition: KW_ODD Exp ;

/* rule 48 */ RelOp: EQ ;
/* rule 49 */ RelOp: NE ;
/* rule 50 */ RelOp: LT ;
/* rule 51 */ RelOp: LE ;
/* rule 52 */ RelOp: GT ;
/* rule 53 */ RelOp: GE ;

/* rule 54 */ Exp: SignOpt Term AddTail ;

/* rule 55 */ SignOpt: PLUS ;
/* rule 56 */ SignOpt: MINUS ;
/* rule 57 */ SignOpt: /* ε */ ;

/* rule 58 */ AddTail: AddOp Term AddTail ;
/* rule 59 */ AddTail: /* ε */ ;

/* rule 60 */ AddOp: PLUS ;
/* rule 61 */ AddOp: MINUS ;

/* rule 62 */ Term: Factor MulTail ;

/* rule 63 */ MulTail: MulOp Factor MulTail ;
/* rule 64 */ MulTail: /* ε */ ;

/* rule 65 */ MulOp: STAR ;
/* rule 66 */ MulOp: SLASH ;

/* rule 67 */ Factor: IDENT ;
/* rule 68 */ Factor: INTEGER ;
/* rule 69 */ Factor: LPAREN Exp RPAREN ;

%%
