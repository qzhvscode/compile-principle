%option noyywrap nounput noinput
%{
#include <stdlib.h>
#include <string.h>

#include "pl0.tab.h"

typedef struct {
  char text[512];
  long long value;
  int line;
  int col;
  int offset;
} Pl0TokenRecord;

typedef struct {
  int line;
  int col;
  int offset;
} Pl0Location;

static Pl0Location pl0_location = {1, 1, 0};

/* 对照 src/lex/lexer.cpp：孤立冒号 E1002、非法字符 E1001、整数越界 E1003。 */
int pl0_lex_error_line = 0;

Pl0TokenRecord pl0_token_record;

static void pl0_record_token(void) {
  size_t length = strlen(yytext);
  if (length >= sizeof(pl0_token_record.text)) length = sizeof(pl0_token_record.text) - 1;
  memcpy(pl0_token_record.text, yytext, length);
  pl0_token_record.text[length] = '\0';
  pl0_token_record.value = 0;
  pl0_token_record.line = pl0_location.line;
  pl0_token_record.col = pl0_location.col;
  pl0_token_record.offset = pl0_location.offset;
}

static void pl0_finish_token(void) {
  pl0_location.col += yyleng;
  pl0_location.offset += yyleng;
}

static void pl0_lex_error(void) {
  if (pl0_lex_error_line == 0) pl0_lex_error_line = pl0_location.line;
}

static long long pl0_integer_value(void) {
  long long value = 0;
  int overflow = 0;
  for (int i = 0; i < yyleng; ++i) {
    const int digit = yytext[i] - '0';
    if (value > (2147483647LL - digit) / 10) {
      overflow = 1;
      break;
    }
    value = value * 10 + digit;
  }
  return overflow ? 0 : value;
}
%}

DIGIT [0-9]
IDENT [A-Za-z][A-Za-z0-9]*

%%
\r\n        { pl0_location.line += 1; pl0_location.col = 1; pl0_location.offset += 2; }
[\r\n]      { pl0_location.line += 1; pl0_location.col = 1; pl0_location.offset += 1; }
[ \t]+      { pl0_location.col += yyleng; pl0_location.offset += yyleng; }

"program"   { pl0_record_token(); pl0_finish_token(); return KW_PROGRAM; }
"const"     { pl0_record_token(); pl0_finish_token(); return KW_CONST; }
"var"       { pl0_record_token(); pl0_finish_token(); return KW_VAR; }
"procedure" { pl0_record_token(); pl0_finish_token(); return KW_PROCEDURE; }
"begin"     { pl0_record_token(); pl0_finish_token(); return KW_BEGIN; }
"end"       { pl0_record_token(); pl0_finish_token(); return KW_END; }
"if"        { pl0_record_token(); pl0_finish_token(); return KW_IF; }
"then"      { pl0_record_token(); pl0_finish_token(); return KW_THEN; }
"else"      { pl0_record_token(); pl0_finish_token(); return KW_ELSE; }
"while"     { pl0_record_token(); pl0_finish_token(); return KW_WHILE; }
"do"        { pl0_record_token(); pl0_finish_token(); return KW_DO; }
"call"      { pl0_record_token(); pl0_finish_token(); return KW_CALL; }
"read"      { pl0_record_token(); pl0_finish_token(); return KW_READ; }
"write"     { pl0_record_token(); pl0_finish_token(); return KW_WRITE; }
"odd"       { pl0_record_token(); pl0_finish_token(); return KW_ODD; }

":="        { pl0_record_token(); pl0_finish_token(); return ASSIGN; }
"<="        { pl0_record_token(); pl0_finish_token(); return LE; }
">="        { pl0_record_token(); pl0_finish_token(); return GE; }
"<>"        { pl0_record_token(); pl0_finish_token(); return NE; }
"+"         { pl0_record_token(); pl0_finish_token(); return PLUS; }
"-"         { pl0_record_token(); pl0_finish_token(); return MINUS; }
"*"         { pl0_record_token(); pl0_finish_token(); return STAR; }
"/"         { pl0_record_token(); pl0_finish_token(); return SLASH; }
"="         { pl0_record_token(); pl0_finish_token(); return EQ; }
"<"         { pl0_record_token(); pl0_finish_token(); return LT; }
">"         { pl0_record_token(); pl0_finish_token(); return GT; }
"("         { pl0_record_token(); pl0_finish_token(); return LPAREN; }
")"         { pl0_record_token(); pl0_finish_token(); return RPAREN; }
","         { pl0_record_token(); pl0_finish_token(); return COMMA; }
";"         { pl0_record_token(); pl0_finish_token(); return SEMICOLON; }

":"         { pl0_lex_error(); pl0_location.col += yyleng; pl0_location.offset += yyleng; }

{DIGIT}+ {
  pl0_record_token();
  pl0_token_record.value = pl0_integer_value();
  if (pl0_token_record.value == 0 && yyleng > 0) {
    int nonzero = 0;
    for (int i = 0; i < yyleng; ++i) if (yytext[i] != '0') nonzero = 1;
    if (nonzero) pl0_lex_error();
  }
  pl0_finish_token();
  return INTEGER;
}

{IDENT} {
  pl0_record_token();
  pl0_finish_token();
  return IDENT;
}

. {
  /* 对照 Lexer::skip_invalid：非法字节簇合并为 E1001，不产生单词。 */
  pl0_lex_error();
  pl0_location.col += yyleng;
  pl0_location.offset += yyleng;
}

<<EOF>> {
  memset(&pl0_token_record, 0, sizeof(pl0_token_record));
  pl0_token_record.line = pl0_location.line;
  pl0_token_record.col = pl0_location.col;
  pl0_token_record.offset = pl0_location.offset;
  return 0;
}
%%
