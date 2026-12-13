#ifndef PORTLIST_H
#define PORTLIST_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint16_t *items;
    uint32_t len;
    uint32_t cap;
} portlist_t;

int portlist_init(portlist_t *list, uint32_t initial_cap);
int portlist_push(portlist_t *list, uint16_t value);
void portlist_clear(portlist_t *list);
int portlist_parse(portlist_t *list, const char *s, uint32_t cap);
#endif
