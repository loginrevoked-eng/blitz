#include "portlist.h"

#include <stdlib.h>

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
