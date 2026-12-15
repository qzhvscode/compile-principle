/* LLVM IR 仅依赖这三个 I/O 入口。用 clang program.ll tools/backend/targets_runtime.c 编译。 */
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <ctype.h>

extern int32_t pc;
static int count;

#ifdef PL0_TEST_STATS
/* 仅供四方差分使用，正常构建不输出统计。 */
static void report_inputs(void) {
    fprintf(stderr, "{\"inputsRead\":%d}\n", count);
}
__attribute__((constructor)) static void init_stats(void) {
    atexit(report_inputs);
}
#endif

void rt_fail(int32_t code, int32_t line) {
    const char *messages[] = {
        "unknown error", "division by zero",    "stack/address out of range", "array index out of bounds",
        "step limit",    "expected int32 input"};
    fprintf(stderr, "PC=%" PRId32 " line %" PRId32 ": %s\n", pc, line,
            messages[code >= 1 && code <= 5 ? code : 0]);
    exit(1);
}
int32_t rt_read(int32_t line) {
    if (count >= 100000) rt_fail(5, line);
    int c;
    char token[128];
    size_t n = 0;
    do {
        c = getchar();
    } while (c != EOF && isspace((unsigned char)c));
    while (c != EOF && !isspace((unsigned char)c)) {
        if (n + 1 >= sizeof token) rt_fail(5, line);
        token[n++] = (char)c;
        c = getchar();
    }
    token[n] = 0;
    char *end;
    errno = 0;
    intmax_t x = strtoimax(token, &end, 10);
    if (!n || end != token + n || errno || x < INT32_MIN || x > INT32_MAX) rt_fail(5, line);
    ++count;
    return (int32_t)x;
}
void rt_write(int32_t n) {
    printf("%" PRId32 "\n", n);
}
