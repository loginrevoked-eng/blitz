#include "scanner.h"
#include "list.h"
#include <stdio.h>
#include <stdlib.h>

struct picker_settings picker_settings_init(char *cidr, uint32_t bucket_width, uint32_t cooldown, IpPickerFlags flags, u16_list_t *ports)
{
    struct picker_settings ps = {
        .cidr = cidr,
        .bucket_width = bucket_width,
        .cooldown = cooldown,
        .flags = flags,
        .ports = ports
    };
    return ps;
}

struct syn_scan_options_t syn_scan_options_init(struct picker_settings *ps, char *key_str, uint32_t key_len, uint16_t src_port, u16_list_t ports, uint32_t pps, uint32_t tick_ms)
{
    struct syn_scan_options_t opt = {
        .ps = ps,
        .key = { .str = key_str, .len = key_len },
        .src_port = src_port,
        .ports = ports,
        .pps = pps,
        .tick_ms = tick_ms
    };
    return opt;
}

int syn_scan_wait(SynScanCtx *ctx, SynScanWaitableComponent component, DWORD timeout_ms, DWORD drain_ms)
{
    if (!ctx) {
        return 1;
    }

    switch (component) {
        case SYN_SCAN_WAIT_QUIT:
            return WaitForSingleObject(ctx->quit.event, timeout_ms) == WAIT_OBJECT_0 ? 0 : 1;

        case SYN_SCAN_WAIT_TX:
            return WaitForSingleObject(ctx->txth, timeout_ms) == WAIT_OBJECT_0 ? 0 : 1;

        case SYN_SCAN_WAIT_RX:
            return WaitForSingleObject(ctx->rxth, timeout_ms) == WAIT_OBJECT_0 ? 0 : 1;

        case SYN_SCAN_WAIT_ALL:
            if (WaitForSingleObject(ctx->quit.event, timeout_ms) != WAIT_OBJECT_0) {
                return 1;
            }

            info("Quit triggered (reason=%d): %s", ctx->quit.reason, ctx->quit.msg ? ctx->quit.msg : "");

            SetEvent(ctx->tx_stop);
            if (WaitForSingleObject(ctx->txth, timeout_ms) != WAIT_OBJECT_0) {
                return 1;
            }

            if (drain_ms > 0 && (ctx->quit.reason == SYN_SCAN_QUIT_POOL_EXHAUSED || ctx->quit.reason == SYN_SCAN_QUIT_FINISHED)) {
                info("Waiting %lums for in-flight replies...", drain_ms);
                Sleep(drain_ms);
            }

            SetEvent(ctx->rx_stop);
            return WaitForSingleObject(ctx->rxth, timeout_ms) == WAIT_OBJECT_0 ? 0 : 1;

        default:
            return 1;
    }
}

bool syn_scan_inittialize(SynScanCtx *ctx, struct syn_scan_options_t *opt)
{
    if (!ctx || !opt || !opt->ps) {
        error("Invalid scan options.");
        return false;
    }

    memset(ctx, 0, sizeof(*ctx));

    require_wpcap();

    struct route_t route;
    if (!route_init(&route)) {
        panic(-1, "No active Ethernet route with a reachable gateway found.");
    }

    char out[1024];
    route_sprintf(&route, out, sizeof(out));
    info("Selected route:\n%s", out);

    syn_scan_config_t cfg;
    syn_cfg_init(&cfg, &route, opt->src_port, (const uint8_t *)opt->key.str, opt->key.len);

    IpPicker *picker = IpPicker_InitSimple(
        opt->ps->cidr,
        opt->ps->bucket_width,
        opt->ps->cooldown,
        opt->ps->ports ? opt->ps->ports->items : NULL,
        opt->ps->ports ? opt->ps->ports->len   : 0,
        opt->ps->flags
    );

    if (!picker) {
        error("Failed to initialize IP picker.");
        u16_list_frees(&opt->ports);
        return false;
    }

    if (syn_scan_init_ctx(ctx, picker, &route, &cfg, opt->ports, opt->pps, opt->tick_ms) != 0) {
        error("Failed to initialize scan context.");
        u16_list_frees(&opt->ports);
        IpPicker_Finalize(picker);
        return false;
    }

    return true;
}


uint32_t syn_scan_render_open_ports_buf(SynScanCtx *ctx, char *out, uint32_t cap)
{
    if (!ctx || !out || cap == 0) {
        return 0;
    }

    uint32_t offset = 0;
    out[0] = '\0';

    scan_target_t res;
    while (list_pop(&ctx->open, &res) == 0) {
        char ip_str[INET_ADDRSTRLEN] = {0};
        inet_ntop(AF_INET, res.ip, ip_str, sizeof(ip_str));

        if (offset < cap) {
            int written = snprintf(out + offset, cap - offset, "OPEN -> %s:%u\n", ip_str, res.port);
            if (written > 0) {
                offset += (uint32_t)written < (cap - offset) ? (uint32_t)written : (cap - offset - 1);
            }
        }
    }

    return offset;
}

char *syn_scan_render_open_ports(SynScanCtx *ctx)
{
    if (!ctx) {
        return NULL;
    }

    uint32_t cap = (uint32_t)(ctx->open.len * 32) + 1;
    char *buf = malloc(cap);
    if (!buf) {
        return NULL;
    }

    syn_scan_render_open_ports_buf(ctx, buf, cap);
    return buf;
}
