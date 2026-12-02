#include "ctx.h"
#include "rx.h"
#include "stats.h"
#include "tx.h"
#include "../arp/sweep.h"
#include "../packet/fnv.h"
#include <stdarg.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winsock2.h>

static int route_interface_cidr(const struct route_t *route, cidr_range_t *out)
{
    if (route == NULL || out == NULL)
        return 1;

    uint32_t address = ntohl(route->if_addr.ipv4);
    uint32_t mask = ntohl(route->if_addr.netmask);
    uint32_t prefix = 0;
    int saw_zero = 0;

    for (int bit = 31; bit >= 0; --bit) {
        if ((mask & (UINT32_C(1) << bit)) != 0) {
            if (saw_zero)
                return 1;
            ++prefix;
        } else {
            saw_zero = 1;
        }
    }

    ipv4_t start = address & mask;
    if (!cidr_init(out, start, start | ~mask))
        return 1;
    out->prefix = prefix;
    return 0;
}

static int ctx_arp_sweep(syn_scan_ctx_t *ctx, const char *target_text)
{
    cidr_range_t target, this_device;
    if (!parse_cidr(&target, target_text) ||
        route_interface_cidr(&ctx->route, &this_device) != 0)
        return 1;


    return arp_sweep(&target, &this_device, &ctx->arp_cache, 1000);
}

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

const char *syn_ctx_quit_reason_to_string(syn_scan_quit_reason_t reason)
{
    switch (reason) {
        case SYN_SCAN_QUIT_RX_DIED:       return "SYN_SCAN_QUIT_RX_DIED";
        case SYN_SCAN_QUIT_TX_DIED:       return "SYN_SCAN_QUIT_TX_DIED";
        case SYN_SCAN_QUIT_CTRL_C:        return "SYN_SCAN_QUIT_CTRL_C";
        case SYN_SCAN_QUIT_PICKER_ERROR_OCCURED: return "SYN_SCAN_QUIT_PICKER_ERROR_OCCURED";
        case SYN_SCAN_QUIT_TX_FINISHED:   return "SYN_SCAN_QUIT_TX_FINISHED";
        default:                          return "SYN_SCAN_QUIT_UNKNOWN";
    }
}

int syn_scan_wait(syn_scan_ctx_t *ctx, SynScanWaitableComponent component,
                  DWORD timeout_ms, DWORD drain_ms)
{
    if (ctx == NULL)
        return 1;

    switch (component) {
        case SYN_SCAN_WAIT_QUIT:
            return WaitForSingleObject(ctx->quit.event, timeout_ms) == WAIT_OBJECT_0 ? 0 : 1;

        case SYN_SCAN_WAIT_TX:
            return WaitForSingleObject(ctx->txth, timeout_ms) == WAIT_OBJECT_0 ? 0 : 1;

        case SYN_SCAN_WAIT_RX:
            return WaitForSingleObject(ctx->rxth, timeout_ms) == WAIT_OBJECT_0 ? 0 : 1;

        case SYN_SCAN_WAIT_ALL:
            if (WaitForSingleObject(ctx->quit.event, timeout_ms) != WAIT_OBJECT_0)
                return 1;

            log("%sQuit triggered (reason=%s): %s%s", ANSI_YELLOW, syn_ctx_quit_reason_to_string(ctx->quit.reason), ctx->quit.msg ? ctx->quit.msg : "", ANSI_RESET);

            SetEvent(ctx->tx_stop);
            if (WaitForSingleObject(ctx->txth, timeout_ms) != WAIT_OBJECT_0)
                return 1;
            if (drain_ms > 0 && ctx->quit.reason == SYN_SCAN_QUIT_TX_FINISHED)
            {
                info("Waiting %lums for in-flight replies...", drain_ms);
                Sleep(drain_ms);
            }

            SetEvent(ctx->rx_stop);
            return WaitForSingleObject(ctx->rxth, timeout_ms) == WAIT_OBJECT_0 ? 0 : 1;

        default:
            return 1;
    }
}

int syn_ctx_sprintf(const syn_scan_ctx_t *ctx, char *out, uint32_t cap)
{
    if (ctx == NULL || out == NULL || cap == 0)
        return -1;

    char route_info[1024];
    if (route_sprintf(&ctx->route, route_info, sizeof(route_info)) < 0)
        return -1;

    int written = snprintf(out, cap,
        "%s\n\n"
        "CIDR: %s\n"
        "Bucket width: %u\n"
        "Cooldown: %u ms\n"
        "Source port: %u\n"
        "Rate: %u packets/s\n"
        "Tick interval: %u ms\n"
        "Ports:",
        route_info,
        ctx->picker.cidr_text ? ctx->picker.cidr_text : "(unset)",
        (unsigned)ctx->picker.bucket_width,
        (unsigned)ctx->picker.cooldown_ms,
        (unsigned)ctx->cfg.src_port,
        (unsigned)ctx->settings.pps,
        (unsigned)ctx->settings.tick_ms);
    if (written < 0)
        return written;

    size_t total = (size_t)written;
    size_t used = total < cap ? total : (size_t)cap - 1;
    if (ctx->picker.ports.len == 0) {
        written = snprintf(out + used, cap - used, " (none)");
        if (written < 0)
            return written;
        total += (size_t)written;
    } else {
        for (uint32_t i = 0; i < ctx->picker.ports.len; ++i) {
            written = snprintf(out + used, cap - used, " %s%u",
                i == 0 ? "" : ",", (unsigned)ctx->picker.ports.items[i]);
            if (written < 0)
                return written;
            total += (size_t)written;
            if (used < cap - 1) {
                size_t remaining = (size_t)cap - used - 1;
                used += (size_t)written < remaining ? (size_t)written : remaining;
            }
        }
    }

    return total > INT_MAX ? -1 : (int)total;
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
    scl_frees(&ctx->open);
    scl_frees(&ctx->alive);
    u16_list_frees(&ctx->ports);
    arp_cache_clear(&ctx->arp_cache);
    scan_target_hashset_clear(&ctx->seen);
    scan_target_hashset_clear(&ctx->covered);
    picker_clear(&ctx->picker);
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

    if (picker_set_cidr(&ctx->picker, picker_cfg->cidr) != PICKER_OK ||
        picker_set_bucket_width(&ctx->picker, picker_cfg->bucket_width) != PICKER_OK ||
        picker_set_cooldown(&ctx->picker, picker_cfg->cooldown) != PICKER_OK ||
        picker_set_ports(&ctx->picker, picker_cfg->ports->items,
                         (uint32_t)picker_cfg->ports->len) != PICKER_OK ||
        picker_set_flags(&ctx->picker, picker_cfg->flags) != PICKER_OK ||
        (picker_cfg->beol_cb != NULL &&
         picker_add_beol_cb(&ctx->picker, picker_cfg->beol_cb,
                            picker_cfg->beol_userdata) != PICKER_OK) ||
        picker_init(&ctx->picker) != PICKER_OK)
    {
        goto fail;
    }

    if (!route_load(&ctx->route))
    {
        goto fail;
    }



    if (arp_cache_init(&ctx->arp_cache, 256) != 0) {
        error("Failed to initialize ARP cache");
        goto fail;
    }


    if (ctx_arp_sweep(ctx, picker_cfg->cidr) != 0) {
        error("ARP sweep failed for %s", picker_cfg->cidr);
        goto fail;
    }


    if (scan_target_hashset_init(&ctx->seen, 65535) != 0 ||
        scan_target_hashset_init(&ctx->covered, 65535) != 0)
    {
        goto fail;
    }

    uint32_t tick_ms = settings->tick_ms ? settings->tick_ms : 10;
    rate_throttle_init(&ctx->rate, settings->pps, tick_ms);

    if (scl_inits(&ctx->open, 64) != 0)
    {
        goto fail;
    }

    if (scl_inits(&ctx->alive, 64) != 0)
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

    //seed our precious stupid fnv syn cookie hashser
    fnv_init_seed();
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

    syn_stat_set_field(&ctx->stats, SYN_SCAN_STAT_SPACE, picker_get_length(&ctx->picker));
    return 0;

fail:
    syn_scan_ctx_clear(ctx);
    return 1;
}
