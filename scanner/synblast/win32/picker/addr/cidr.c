#include "cidr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *copy_text(const char *text)
{
    size_t len = strlen(text);
    char *copy = malloc(len + 1);
    if (copy != NULL)
        memcpy(copy, text, len + 1);
    return copy;
}

static int parse_decimal(const char **text, int max_digits, unsigned long max_value, unsigned long *out)
{
    const char *cursor = *text;
    unsigned long value = 0;
    int digits = 0;
    while (*cursor >= '0' && *cursor <= '9') {
        if (++digits > max_digits)
            return 0;
        value = value * 10 + (unsigned long)(*cursor++ - '0');
    }
    if (digits == 0 || value > max_value)
        return 0;
    *out = value;
    *text = cursor;
    return 1;
}

static uint32_t prefix_to_mask(unsigned long prefix)
{
    return prefix == 0 ? 0 : UINT32_MAX << (32 - prefix);
}

int cidr_init(cidr_range_t *range, ipv4_t start, ipv4_t end)
{
    if (range == NULL || start > end)
        return 0;
    range->start = start;
    range->end = end;
    range->prefix = 32;
    return 1;
}

uint64_t cidr_range_len(const cidr_range_t *range)
{
    return range == NULL || range->start > range->end ? 0 :
        (uint64_t)range->end - range->start + 1;
}

size_t batch_index_from_ip(const cidr_range_t *range, uint32_t spacing, ipv4_t ip)
{
    if (range == NULL || range->start > range->end || ip < range->start || ip > range->end)
        return SIZE_MAX;
    return (size_t)(((uint64_t)ip - range->start) / ((uint64_t)spacing + 1));
}

int parse_cidr(cidr_range_t *range, const char *text)
{
    if (range == NULL || text == NULL)
        return 0;
    const char *cursor = text;
    ipv4_t ip = 0;
    unsigned long octet, prefix = 32;
    for (int index = 0; index < 4; ++index) {
        if (!parse_decimal(&cursor, 3, 255, &octet))
            return 0;
        ip = (ip << 8) | (ipv4_t)octet;
        if (index < 3) {
            if (*cursor != '.')
                return 0;
            ++cursor;
        }
    }
    if (*cursor == '/') {
        ++cursor;
        if (!parse_decimal(&cursor, 2, 32, &prefix))
            return 0;
    }
    if (*cursor != '\0')
        return 0;

    uint32_t mask = prefix_to_mask(prefix);
    ipv4_t start = ip & mask;
    if (!cidr_init(range, start, start | ~mask))
        return 0;
    range->prefix = (uint32_t)prefix;
    return 1;
}

int cidr_overlapped(const cidr_range_t *a, const cidr_range_t *b, cidr_range_t *out)
{
    if (a == NULL || b == NULL || out == NULL ||
        a->start > a->end || b->start > b->end)
        return 1;
    ipv4_t start = a->start > b->start ? a->start : b->start;
    ipv4_t end = a->end < b->end ? a->end : b->end;
    if (start > end)
        return 1;
    out->start = start;
    out->end = end;
    out->prefix = a->prefix > b->prefix ? a->prefix : b->prefix;
    return 0;
}

int cidr_overlapped_text(const char *a_text, const char *b_text, cidr_range_t *out)
{
    cidr_range_t a, b;
    if (!parse_cidr(&a, a_text) || !parse_cidr(&b, b_text))
        return 1;
    return cidr_overlapped(&a, &b, out);
}

int ipv4_repr(uint32_t addr, char *buf, uint32_t cap)
{
    if (buf == NULL || cap == 0)
        return 0;
    int length = snprintf(buf, cap, "%u.%u.%u.%u", (unsigned)(addr >> 24),
        (unsigned)((addr >> 16) & 0xff), (unsigned)((addr >> 8) & 0xff),
        (unsigned)(addr & 0xff));
    if (length < 0 || (uint32_t)length >= cap) {
        buf[0] = '\0';
        return 0;
    }
    return 1;
}

char *cidr_range_repr(const cidr_range_t *range)
{
    if (range == NULL)
        return NULL;
    char text[40];
    int length = snprintf(text, sizeof text, "%u.%u.%u.%u-%u.%u.%u.%u",
        (unsigned)(range->start >> 24), (unsigned)((range->start >> 16) & 0xff),
        (unsigned)((range->start >> 8) & 0xff), (unsigned)(range->start & 0xff),
        (unsigned)(range->end >> 24), (unsigned)((range->end >> 16) & 0xff),
        (unsigned)((range->end >> 8) & 0xff), (unsigned)(range->end & 0xff));
    return length < 0 || (size_t)length >= sizeof text ? NULL : copy_text(text);
}

char *cidr_enumerator_repr(const cidr_enumerator_t *enumerator)
{
    if (enumerator == NULL)
        return NULL;
    if (!enumerator->started)
        return copy_text("cidr_enumerator(not started)");
    if (enumerator->finished)
        return copy_text("cidr_enumerator(finished)");
    char next[16];
    if (!ipv4_repr(enumerator->next, next, sizeof next))
        return NULL;
    char text[64];
    int length = snprintf(text, sizeof text, "cidr_enumerator(next=%s)", next);
    return length < 0 || (size_t)length >= sizeof text ? NULL : copy_text(text);
}

void cidr_enumerator_init(cidr_enumerator_t *enumerator)
{
    if (enumerator != NULL)
        *enumerator = (cidr_enumerator_t){0};
}

int enumerate_cidr(cidr_enumerator_t *enumerator, const cidr_range_t *range, ipv4_t *ip)
{
    if (enumerator == NULL || range == NULL || ip == NULL ||
        range->start > range->end || enumerator->finished)
        return 0;
    if (!enumerator->started) {
        enumerator->next = range->start;
        enumerator->started = 1;
    }
    if (enumerator->next < range->start || enumerator->next > range->end) {
        enumerator->finished = 1;
        return 0;
    }
    *ip = enumerator->next;
    if (enumerator->next == range->end)
        enumerator->finished = 1;
    else
        ++enumerator->next;
    return 1;
}
