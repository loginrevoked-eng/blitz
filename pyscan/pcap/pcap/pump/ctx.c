#include "ctx.h"
#include "rx.h"
#include "stats.h"
#include "tx.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

void syn_scan_trigger_quit(syn_scan_ctx_t *ctx, syn_scan_quit_reason_t reason, const char *fmt, ...)
{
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

void syn_scan_ctx_clear(syn_scan_ctx_t *ctx)
{
    if (!ctx) {
        return;
    }

    if (ctx->txth)       CloseHandle(ctx->txth);
    if (ctx->rxth)       CloseHandle(ctx->rxth);
    if (ctx->tx_stop)    CloseHandle(ctx->tx_stop);
    if (ctx->rx_stop)    CloseHandle(ctx->rx_stop);
    if (ctx->quit.event) CloseHandle(ctx->quit.event);

    free(ctx->quit.msg);
    list_frees(&ctx->open);
    list_frees(&ctx->alive);
    u16_list_frees(&ctx->ports);
    scan_target_hashset_clear(&ctx->seen);
    if (ctx->picker) IpPicker_Finalize(ctx->picker);
    memset(ctx, 0, sizeof(*ctx));
}

int syn_scan_ctx_add_port(syn_scan_ctx_t *ctx, uint16_t port)
{
    if (!ctx) {
        return 1;
    }

    u16_list_t *ports_p = &ctx->ports;
    u16_list_push(&ports_p, port);
    return 0;
}

int syn_scan_init_ctx(syn_scan_ctx_t *ctx, const struct picker_settings *picker_cfg, const syn_scan_options_t *cfg, const syn_scan_settings_t *settings)
{
    if (!ctx || !picker_cfg || !picker_cfg->cidr || !picker_cfg->ports || !cfg || !settings)
    {
        return 1;
    }

    memset(ctx, 0, sizeof(*ctx));

    ctx->cfg      = *cfg;
    ctx->settings = *settings;
    ctx->stats    = syn_scan_stat_init();
    InitializeSRWLock(&ctx->lock);

    ctx->picker = IpPicker_InitSimple(
        picker_cfg->cidr,
        picker_cfg->bucket_width,
        picker_cfg->cooldown,
        picker_cfg->ports->items,
        (uint32_t)picker_cfg->ports->len,
        picker_cfg->flags
    );
    if (!ctx->picker)
    {
        goto fail;
    }

    if (!route_load(&ctx->route))
    {
        goto fail;
    }

    if (scan_target_hashset_init(&ctx->seen, 65535) != 0)
    {
        goto fail;
    }

    uint32_t tick_ms = settings->tick_ms ? settings->tick_ms : 10;
    rate_throttle_init(&ctx->rate, settings->pps, tick_ms);

    if (list_inits(&ctx->open, 64) != 0)
    {
        goto fail;
    }

    if (list_inits(&ctx->alive, 64) != 0)
    {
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

    syn_stat_set_field(&ctx->stats, SYN_SCAN_STAT_SPACE, IpPicker_GetLength(ctx->picker));
    return 0;

fail:
    syn_scan_ctx_clear(ctx);
    return 1;
}
