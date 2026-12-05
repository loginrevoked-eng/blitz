#ifndef DBG_H
#define DBG_H

#include <stdio.h>
#include <string.h>
#include "../scanlogger/scanlogger.h"

typedef enum { SYM_INT, SYM_UINT, SYM_DOUBLE, SYM_STR, SYM_ULL } SymType;

typedef struct {
    const char *name;
    SymType     type;
    const void *ptr;   /* points at the live variable */
} Symbol;

/* picks the type tag automatically (C11). unsupported types fail to compile */
#define SYM(var) { #var, _Generic((var),      \
    int:                SYM_INT,              \
    unsigned int:       SYM_UINT,             \
    double:             SYM_DOUBLE,           \
    unsigned long long: SYM_ULL,              \
    char *:             SYM_STR,              \
    const char *:       SYM_STR), &(var) }

#ifndef DBGBRK

/* release build: compiles completely out */
#define breakpoint(...) ((void)0)

#else

static inline void print_symbol(const Symbol *s)
{
    printf("%s = ", s->name);
    switch (s->type) {
    case SYM_INT:    printf("%d\n", *(const int *)s->ptr); break;
    case SYM_UINT:   printf("%u\n", *(const unsigned int *)s->ptr); break;
    case SYM_DOUBLE: printf("%g\n", *(const double *)s->ptr); break;
    case SYM_ULL: {
        unsigned long long v = *(const unsigned long long *)s->ptr;
        printf("%llu (0x%llX)\n", v, v);
        break;
    }
    case SYM_STR: {
        const char *str = *(const char *const *)s->ptr;
        if (str) printf("\"%s\"\n", str);
        else     puts("NULL");
        break;
    }
    }
}

static inline const Symbol *find_symbol(const Symbol *syms, size_t n, const char *name)
{
    for (size_t i = 0; i < n; i++)
        if (strcmp(syms[i].name, name) == 0)
            return &syms[i];
    return NULL;
}

static inline void debug_brk(const Symbol *syms, size_t n)
{
    enum scan_logger_level old_log_level = scan_logger_set_off();
    char line[128];

    for (;;) {
        printf(">put symbol here: ");
        fflush(stdout);

        if (!fgets(line, sizeof line, stdin))   /* EOF */
            break;

        size_t len = strcspn(line, "\r\n");
        if (line[len] == '\0' && !feof(stdin)) { /* too long, drop the rest */
            int c;
            while ((c = getchar()) != '\n' && c != EOF) {}
            puts("input too long");
            continue;
        }
        line[len] = '\0';

        const Symbol *s = find_symbol(syms, n, line);
        if (s)
            print_symbol(s);
        else if (strcmp(line, "c") == 0 || strcmp(line, "q") == 0)
            break;
        else if (strcmp(line, "ls") == 0)
            for (size_t i = 0; i < n; i++) puts(syms[i].name);
        else
            printf("unknown symbol: '%s'\n", line);
    }
    scan_logger_set_level(old_log_level);
}

/* supports both breakpoint(SYM(a), SYM(b)) and empty breakpoint() */
#define breakpoint(...) do {                                           \
    Symbol _syms[] = { __VA_ARGS__ __VA_OPT__(,) { NULL, 0, NULL } };  \
    size_t _n = (sizeof(_syms) / sizeof(_syms[0])) - 1;                \
    debug_brk(_syms, _n);                                              \
} while (0)

#endif /* DBGBRK */

#endif /* DBG_H */
