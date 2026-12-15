/* tools/flexbison/main.c —— 对照前端命令行：--tokens 输出词法流 JSON，--parse 输出接受/拒绝判定。 */
#include <stdio.h>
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

extern FILE *yyin;
extern int yylex(void);
extern int yyparse(void);
extern int pl0_lex_error_line;
extern int pl0_parse_error_line;
extern Pl0TokenRecord pl0_token_record;

static void write_json_string(const char *text) {
  putchar('"');
  for (const unsigned char *p = (const unsigned char *)text; *p != '\0'; ++p) {
    switch (*p) {
      case '"': fputs("\\\"", stdout); break;
      case '\\': fputs("\\\\", stdout); break;
      case '\n': fputs("\\n", stdout); break;
      case '\r': fputs("\\r", stdout); break;
      case '\t': fputs("\\t", stdout); break;
      default:
        if (*p < 0x20) printf("\\u%04x", *p);
        else putchar(*p);
        break;
    }
  }
  putchar('"');
}

static int token_kind(int token, const char **name) {
  switch (token) {
    case 0: *name = "EOF"; return 0;
    case KW_PROGRAM: *name = "program"; return 4;
    case KW_CONST: *name = "const"; return 5;
    case KW_VAR: *name = "var"; return 6;
    case KW_PROCEDURE: *name = "procedure"; return 7;
    case KW_BEGIN: *name = "begin"; return 8;
    case KW_END: *name = "end"; return 9;
    case KW_IF: *name = "if"; return 10;
    case KW_THEN: *name = "then"; return 11;
    case KW_ELSE: *name = "else"; return 12;
    case KW_WHILE: *name = "while"; return 13;
    case KW_DO: *name = "do"; return 14;
    case KW_CALL: *name = "call"; return 15;
    case KW_READ: *name = "read"; return 16;
    case KW_WRITE: *name = "write"; return 17;
    case KW_ODD: *name = "odd"; return 18;
    case PLUS: *name = "+"; return 19;
    case MINUS: *name = "-"; return 20;
    case STAR: *name = "*"; return 21;
    case SLASH: *name = "/"; return 22;
    case EQ: *name = "="; return 23;
    case NE: *name = "<>"; return 24;
    case LT: *name = "<"; return 25;
    case LE: *name = "<="; return 26;
    case GT: *name = ">"; return 27;
    case GE: *name = ">="; return 28;
    case ASSIGN: *name = ":="; return 29;
    case LPAREN: *name = "("; return 30;
    case RPAREN: *name = ")"; return 31;
    case COMMA: *name = ","; return 32;
    case SEMICOLON: *name = ";"; return 33;
    case IDENT: *name = "IDENT"; return 2;
    case INTEGER: *name = "INTEGER"; return 3;
    default: *name = "ERROR"; return 1;
  }
}

static int print_tokens(FILE *input) {
  yyin = input;
  pl0_lex_error_line = 0;
  putchar('[');
  int first = 1;
  for (;;) {
    const int token = yylex();
    const char *name = "?";
    const int kind = token_kind(token, &name);
    if (!first) putchar(',');
    first = 0;
    printf("{\"kind\":%d,\"name\":", kind);
    write_json_string(name);
    fputs(",\"lexeme\":", stdout);
    write_json_string(pl0_token_record.text);
    printf(",\"value\":%lld,\"line\":%d,\"col\":%d,\"offset\":%d}",
           pl0_token_record.value, pl0_token_record.line, pl0_token_record.col,
           pl0_token_record.offset);
    if (token == 0) break;
  }
  fputs("]\n", stdout);
  return 0;
}

int main(int argc, char **argv) {
  if (argc != 3) {
    fprintf(stderr, "用法：pl0_flexbison --tokens|--parse <文件>\n");
    return 2;
  }
  FILE *input = fopen(argv[2], "rb");
  if (!input) {
    fprintf(stderr, "pl0_flexbison：打不开文件 %s\n", argv[2]);
    return 1;
  }
  int status = 0;
  if (strcmp(argv[1], "--tokens") == 0) {
    status = print_tokens(input);
  } else if (strcmp(argv[1], "--parse") == 0) {
    yyin = input;
    pl0_lex_error_line = 0;
    pl0_parse_error_line = 0;
    const int parse_status = yyparse();
    const int accept = parse_status == 0 && pl0_lex_error_line == 0;
    int line = 0;
    if (!accept) {
      line = pl0_lex_error_line != 0 ? pl0_lex_error_line : pl0_parse_error_line;
    }
    printf("{\"accept\":%s,\"line\":%d}\n", accept ? "true" : "false", line);
  } else {
    fprintf(stderr, "pl0_flexbison：未知模式 %s（应为 --tokens 或 --parse）\n", argv[1]);
    status = 2;
  }
  fclose(input);
  return status;
}
