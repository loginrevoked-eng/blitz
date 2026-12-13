#ifndef LIST_H
#define LIST_H

#include <stddef.h>
#include <stdint.h>

#include "../packet/pkt.h"

/* --- scan_target_t list --- */

typedef struct {
    scan_target_t *targets;
    uint32_t       len;
    uint32_t       cap;
} scan_target_list_t;

int  stl_init(scan_target_list_t **list, uint32_t initial_cap);
int  stl_inits(scan_target_list_t *list, uint32_t initial_cap);

int  stl_ensure_cap(scan_target_list_t **list, size_t more);
int  stl_push(scan_target_list_t **list, scan_target_t out);
int  stl_pop(scan_target_list_t *list, scan_target_t *out);
const scan_target_t *stl_getlast(const scan_target_list_t *list);

void stl_free(scan_target_list_t **list);
void stl_frees(scan_target_list_t *list);

#endif // LIST_H
