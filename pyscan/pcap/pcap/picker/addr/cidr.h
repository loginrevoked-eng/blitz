#ifndef CIDR_H
#define CIDR_H

#include <stddef.h>
#include <stdint.h>

typedef uint32_t ipv4_t;

typedef struct {
    ipv4_t start;
    ipv4_t end;
    uint32_t prefix;
} cidr_range_t;

typedef struct {
    ipv4_t next;
    int started;
    int finished;
} cidr_enumerator_t;

int cidr_init(cidr_range_t *range, ipv4_t start, ipv4_t end);
int parse_cidr(cidr_range_t *range, const char *text);
/* Returns 1 when there is no overlap; returns 0 and writes the overlap otherwise. */
int cidr_overlapped(const cidr_range_t *a, const cidr_range_t *b, cidr_range_t *out);
int cidr_overlapped_text(const char *a_text, const char *b_text, cidr_range_t *out);
uint64_t cidr_range_len(const cidr_range_t *range);
size_t batch_index_from_ip(const cidr_range_t *range, uint32_t spacing, ipv4_t ip);
int ipv4_repr(uint32_t addr, char *buf, uint32_t cap);
char *cidr_range_repr(const cidr_range_t *range);
char *cidr_enumerator_repr(const cidr_enumerator_t *enumerator);
void cidr_enumerator_init(cidr_enumerator_t *enumerator);
int enumerate_cidr(cidr_enumerator_t *enumerator, const cidr_range_t *range, ipv4_t *ip);

#endif
