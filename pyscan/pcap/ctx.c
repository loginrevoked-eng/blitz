#include "ctx.h"
#include "rx.h"
#include "stats.h"
#include "tx.h"

void syn_scan_trigger_quit(SynScanCtx *ctx, SynScanQuitReason reason, const char *fmt, ...) {
    AcquireSRWLockExclusive(&ctx->lock);
    if (WaitForSingleObject(ctx->quit.event, 0) != WAIT_OBJECT_0)
    {
        if (fmt) {
            va_list ap;
            va_start(ap, fmt);
            ctx->quit.msg = strfv(fmt, ap);
            va_end(ap);
        } else {
            ctx->quit.msg = NULL;
        }

        ctx->quit.reason = reason;
        SetEvent(ctx->quit.event);
    }
    ReleaseSRWLockExclusive(&ctx->lock);
}

void syn_scan_ctx_clear(SynScanCtx *ctx)
{
    if (!ctx) {
        return;
    }

    if (ctx->txth)  CloseHandle(ctx->txth);
    if (ctx->rxth)  CloseHandle(ctx->rxth);
    if (ctx->tx_stop)    CloseHandle(ctx->tx_stop);
    if (ctx->rx_stop)    CloseHandle(ctx->rx_stop);
    if (ctx->quit.event) CloseHandle(ctx->quit.event);

    free(ctx->quit.msg);
    list_frees(&ctx->open);
    list_frees(&ctx->alive);
    u16_list_frees(&ctx->ports);
    SynScannerHashSet_Free(ctx->seen);
    memset(ctx, 0, sizeof(*ctx));
}



int syn_scan_init_ctx(SynScanCtx *ctx, IpPicker *picker, struct route_t *route, const syn_scan_config_t *cfg, u16_list_t ports, uint32_t pps, uint32_t tick_ms)
{

    if (!ctx || !picker || !route || !cfg || !ports.items || ports.len == 0) {
        return 1;
    }

    memset(ctx, 0, sizeof(*ctx));

    ctx->picker = picker;
    ctx->route  = *route;
    ctx->cfg    = *cfg;
    ctx->ports  = ports;
    ctx->seen = SynScannerHashSet_New(65535);
    ctx->settings = (syn_scan_settings_t){.pps = pps};
    ctx->stats = syn_scan_stat_init();
    rate_throttle_init(&ctx->rate, pps, tick_ms);
    InitializeSRWLock(&ctx->lock);

    if (list_inits(&ctx->open, 64) != 0)
    {
        goto fail;
    }

    if (list_inits(&ctx->alive, 64) != 0) {
        goto fail;
    }

    ctx->tx_stop    = CreateEvent(NULL, TRUE, FALSE, NULL);
    ctx->rx_stop    = CreateEvent(NULL, TRUE, FALSE, NULL);
    ctx->quit.event = CreateEvent(NULL, TRUE, FALSE, NULL);

    if (!ctx->tx_stop || !ctx->rx_stop || !ctx->quit.event)
    {
        goto fail;
    }

    ctx->rxth = CreateThread(NULL, 0, syn_scan_rx, ctx, 0, NULL);
    if (!ctx->rxth)
    {
        goto fail;
    }

    ctx->txth = CreateThread(NULL, 0, syn_scan_tx, ctx, 0, NULL);
    if (!ctx->txth)
    {
        SetEvent(ctx->rx_stop);
        WaitForSingleObject(ctx->rxth, INFINITE);
        goto fail;
    }

    syn_stat_set_field(&ctx->stats, SYN_SCAN_STAT_SPACE, IpPicker_GetLength());
    return 0;

fail:
    syn_scan_ctx_clear(ctx);
    return 1;
}
