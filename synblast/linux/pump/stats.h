#ifndef SYN_SCAN_STATS_H
#define SYN_SCAN_STATS_H

#include <stdatomic.h>
#include <stdint.h>

typedef struct SynScanCtx SynScanCtx;
typedef struct SynScanCtx syn_scan_ctx_t;

typedef enum {
    SYN_SCAN_STAT_STARTED,
    SYN_SCAN_STAT_PKTS,
    SYN_SCAN_STAT_OPEN,
    SYN_SCAN_STAT_CLOSED,
    SYN_SCAN_STAT_ALIVE,
    SYN_SCAN_STAT_TX,
    SYN_SCAN_STAT_RX,
    SYN_SCAN_STAT_SPACE,
    SYN_SCAN_STAT_COVERED
} SynScanStatsFileds;

typedef enum {
    SYN_SCAN_STAT_INCREMENT,
    SYN_SCAN_STAT_DECREMENT
} SynScanStatUpdateType;

typedef struct {
    atomic_uint_fast64_t started;
    atomic_uint_fast64_t pkts;
    atomic_uint_fast64_t open;
    atomic_uint_fast64_t closed;
    atomic_uint_fast64_t alive;
    atomic_uint_fast64_t tx;
    atomic_uint_fast64_t rx;
    atomic_uint_fast64_t space;
    atomic_uint_fast64_t covered;
} SynScanStats;

SynScanStats syn_scan_stat_init(void);
void syn_stat_set_field(SynScanStats *stats, SynScanStatsFileds field, uint64_t value);
void syn_stat_update_field(SynScanStats *stats, SynScanStatsFileds field, SynScanStatUpdateType type);

/* Return snprintf's required character count (excluding NUL), or -1 on error. */
int syn_scan_format_stats(SynScanCtx *ctx, char *out, uint32_t cap);
int syn_stats_summary_prose(syn_scan_ctx_t *ctx, char *out, uint32_t cap);
/* Heap-allocated variants; caller owns the returned string and must free it. */
char *syn_stats_one_liner_new(const SynScanCtx *ctx);
char *syn_stats_summary_prose_new(const SynScanCtx *ctx);

#endif // SYN_SCAN_STATS_H
