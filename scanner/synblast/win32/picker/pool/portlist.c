#include "portlist.h"

#include <stdlib.h>



#include <strings.h>

#include "portlist.h"
#include <stdlib.h>
#include <strings.h>

int portlist_parse(portlist_t *list, const char *s, uint32_t cap)
{
    if (!list || !s || !*s || cap == 0) return 1;

    if (strcasecmp(s, "all") == 0) {
        for (uint32_t p = 1; p <= 65535u; p++)
            if (list->len >= cap || portlist_push(list, (uint16_t)p) != 0) return 1;
        return 0;
    }

    while (*s) {
        char *end = NULL;
        unsigned long a = strtoul(s, &end, 10);
        if (end == s || a == 0 || a > 65535UL) return 1;

        unsigned long b = a;
        if (*end == '-') {
            s = end + 1;
            b = strtoul(s, &end, 10);
            if (end == s || b == 0 || b > 65535UL) return 1;   // a > b check removed
            if (a > b) { unsigned long t = a; a = b; b = t; }  // reversed: just swap
        }

        for (unsigned long p = a; p <= b; p++)
            if (list->len >= cap || portlist_push(list, (uint16_t)p) != 0) return 1;

        if (*end == '\0') return 0;
        if (*end != ',') return 1;
        s = end + 1;
    }

    return 1;
}

int portlist_init(portlist_t *list, uint32_t initial_cap)
{
    if (list == NULL)
        return 1;
    if (initial_cap == 0)
        initial_cap = 16;
    list->items = malloc((size_t)initial_cap * sizeof *list->items);
    if (list->items == NULL) {
        list->len = 0;
        list->cap = 0;
        return 1;
    }
    list->len = 0;
    list->cap = initial_cap;
    return 0;
}

int portlist_push(portlist_t *list, uint16_t value)
{
    if (list == NULL)
        return 1;
    if (list->len == list->cap) {
        uint32_t cap = list->cap == 0 ? 16 : list->cap * 2;
        uint16_t *items = realloc(list->items, (size_t)cap * sizeof *items);
        if (items == NULL)
            return 1;
        list->items = items;
        list->cap = cap;
    }
    list->items[list->len++] = value;
    return 0;
}

void portlist_clear(portlist_t *list)
{
    if (list == NULL)
        return;
    free(list->items);
    *list = (portlist_t){0};
}
