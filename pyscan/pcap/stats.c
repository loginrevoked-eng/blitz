#include "stats.h"
#include "ctx.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static uint64_t stats_load(const atomic_uint_fast64_t *field)
{
    return (uint64_t)atomic_load_explicit(field, memory_order_relaxed);
}

static atomic_uint_fast64_t *stats_field(SynScanStats *stats, SynScanStatsFileds field)
{
    switch (field) {
        case SYN_SCAN_STAT_PKTS:    return &stats->pkts;
        case SYN_SCAN_STAT_OPEN:    return &stats->open;
        case SYN_SCAN_STAT_CLOSED:  return &stats->closed;
        case SYN_SCAN_STAT_ALIVE:   return &stats->alive;
        case SYN_SCAN_STAT_TX:      return &stats->tx;
        case SYN_SCAN_STAT_RX:      return &stats->rx;
        case SYN_SCAN_STAT_SPACE:   return &stats->space;
        case SYN_SCAN_STAT_COVERED: return &stats->covered;
        default:                    return NULL;
    }
}

static int stats_format(const SynScanCtx *ctx, char *out, uint32_t cap, int prose)
{
    if (ctx == NULL || (out == NULL && cap != 0))
        return -1;

    const SynScanStats *stats = &ctx->stats;
    uint64_t started = stats_load(&stats->started);
    uint64_t pkts = stats_load(&stats->pkts);
    uint64_t open = stats_load(&stats->open);
    uint64_t closed = stats_load(&stats->closed);
    uint64_t alive = stats_load(&stats->alive);
    uint64_t tx = stats_load(&stats->tx);
    uint64_t rx = stats_load(&stats->rx);
    uint64_t space = stats_load(&stats->space);
    uint64_t covered = stats_load(&stats->covered);
    time_t now = time(NULL);
    uint64_t elapsed = started != 0 && now >= (time_t)started
        ? (uint64_t)now - started : 0;
    double coverage = space != 0 ? (double)covered * 100.0 / (double)space : 0.0;

    if (prose) {
        return snprintf(out, cap,
            "Scan elapsed: %" PRIu64 " seconds. Sent %" PRIu64
            " SYN packets (%" PRIu64 " TX); received %" PRIu64
            " replies; %" PRIu64 " unique responding endpoints (%" PRIu64
            " open, %" PRIu64 " closed). Coverage: %" PRIu64
            " of %" PRIu64 " addresses (%.1f%%).",
            elapsed, pkts, tx, rx, alive, open, closed, covered, space, coverage);
    }

    return snprintf(out, cap,
        "SYN sent=%" PRIu64 " tx=%" PRIu64 " rx=%" PRIu64
        " | alive=%" PRIu64 " open=%" PRIu64 " closed=%" PRIu64
        " | covered=%" PRIu64 "/%" PRIu64 " (%.1f%%)",
        pkts, tx, rx, alive, open, closed, covered, space, coverage);
}

static char *stats_format_new(const SynScanCtx *ctx, int prose)
{
    int needed = stats_format(ctx, NULL, 0, prose);
    if (needed < 0)
        return NULL;

    char *out = malloc((size_t)needed + 1);
    if (out == NULL)
        return NULL;
    if (stats_format(ctx, out, (uint32_t)needed + 1, prose) < 0) {
        free(out);
        return NULL;
    }
    return out;
}

int syn_stats_one_liner(const SynScanCtx *ctx, char *out, uint32_t cap)
{
    return stats_format(ctx, out, cap, 0);
}

int syn_stats_summary_prose(const SynScanCtx *ctx, char *out, uint32_t cap)
{
    return stats_format(ctx, out, cap, 1);
}

char *syn_stats_one_liner_new(const SynScanCtx *ctx)
{
    return stats_format_new(ctx, 0);
}

char *syn_stats_summary_prose_new(const SynScanCtx *ctx)
{
    return stats_format_new(ctx, 1);
}

SynScanStats syn_scan_stat_init(void)
{
    SynScanStats stats;

    time_t now = time(NULL);
    atomic_init(&stats.started, (now != (time_t)-1) ? (uint64_t)now : 0);
    atomic_init(&stats.pkts, 0);
    atomic_init(&stats.open, 0);
    atomic_init(&stats.closed, 0);
    atomic_init(&stats.alive, 0);
    atomic_init(&stats.tx, 0);
    atomic_init(&stats.rx, 0);
    atomic_init(&stats.space, 0);
    atomic_init(&stats.covered, 0);
    return stats;
}

void syn_stat_set_field(SynScanStats *stats, SynScanStatsFileds field, uint64_t value)
{
    if (stats == NULL)
        return;

    if (field == SYN_SCAN_STAT_STARTED) {
        atomic_store_explicit(&stats->started, value, memory_order_relaxed);
        return;
    }

    atomic_uint_fast64_t *target = stats_field(stats, field);
    if (target != NULL)
        atomic_store_explicit(target, value, memory_order_relaxed);
}

void syn_stat_update_field(SynScanStats *stats, SynScanStatsFileds field, SynScanStatUpdateType type)
{
    if (stats == NULL)
        return;

    if (field == SYN_SCAN_STAT_STARTED) {
        if (type == SYN_SCAN_STAT_INCREMENT)
            atomic_fetch_add_explicit(&stats->started, 1, memory_order_relaxed);
        else if (type == SYN_SCAN_STAT_DECREMENT)
            atomic_fetch_sub_explicit(&stats->started, 1, memory_order_relaxed);
        return;
    }

    atomic_uint_fast64_t *target = stats_field(stats, field);
    if (target == NULL)
        return;

    if (type == SYN_SCAN_STAT_INCREMENT)
        atomic_fetch_add_explicit(target, 1, memory_order_relaxed);
    else if (type == SYN_SCAN_STAT_DECREMENT)
        atomic_fetch_sub_explicit(target, 1, memory_order_relaxed);
}
