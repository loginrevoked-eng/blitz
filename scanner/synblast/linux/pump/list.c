#include "list.h"

#include <stdlib.h>

/* --- scan_target_t list --- */

int stl_init(scan_target_list_t **list, uint32_t initial_cap) {
    if (!list) {
        return 1;
    }

    if (initial_cap == 0) {
        initial_cap = 16;
    }

    scan_target_list_t *l = (scan_target_list_t *)malloc(sizeof(scan_target_list_t));
    if (!l) {
        *list = NULL;
        return 1;
    }

    l->targets = (scan_target_t *)malloc(initial_cap * sizeof(scan_target_t));
    if (!l->targets) {
        free(l);
        *list = NULL;
        return 1;
    }

    l->len = 0;
    l->cap = initial_cap;
    *list = l;
    return 0;
}

int stl_inits(scan_target_list_t *list, uint32_t initial_cap) {
    if (!list) {
        return 1;
    }

    if (initial_cap == 0) {
        initial_cap = 16;
    }

    list->targets = (scan_target_t *)malloc(initial_cap * sizeof(scan_target_t));
    if (!list->targets) {
        list->len = 0;
        list->cap = 0;
        return 1;
    }

    list->len = 0;
    list->cap = initial_cap;
    return 0;
}

int stl_ensure_cap(scan_target_list_t **list, size_t more) {
    if (!list || !*list) {
        return 1;
    }

    scan_target_list_t *l = *list;
    if ((size_t)l->len + more <= (size_t)l->cap) {
        return 0;
    }

    size_t new_cap = l->cap ? (size_t)l->cap * 2 : 16;
    while (new_cap < (size_t)l->len + more) {
        new_cap *= 2;
    }

    scan_target_t *new_buf = (scan_target_t *)realloc(l->targets, new_cap * sizeof(scan_target_t));
    if (!new_buf) {
        return 1;
    }

    l->targets = new_buf;
    l->cap = (uint32_t)new_cap;
    return 0;
}

int stl_push(scan_target_list_t **list, scan_target_t out) {
    int r = stl_ensure_cap(list, 1);
    if (r) return r;

    scan_target_list_t *l = *list;
    l->targets[l->len++] = out;
    return 0;
}

int stl_pop(scan_target_list_t *list, scan_target_t *out) {
    if (!list || list->len == 0 || !out) {
        return 1;
    }

    *out = list->targets[--list->len];
    return 0;
}

const scan_target_t *stl_getlast(const scan_target_list_t *list) {
    if (!list || list->len == 0) {
        return NULL;
    }

    return &list->targets[list->len - 1];
}

void stl_free(scan_target_list_t **list) {
    if (!list || !*list) {
        return;
    }

    free((*list)->targets);
    free(*list);
    *list = NULL;
}

void stl_frees(scan_target_list_t *list) {
    if (!list) {
        return;
    }

    free(list->targets);
    list->targets = NULL;
    list->len = 0;
    list->cap = 0;
}
