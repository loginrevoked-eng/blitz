#include "ctx.h"
#include "methods_internal.h"
#include "../picker/picker.h"
#include "rx.h"
#include "stats.h"
#include "tx.h"
#include "../arp/sweep.h"
#include "../packet/fnv.h"
#include "../posix_sync.h"
#include <stdarg.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <openssl/rand.h>
#include "../posix_sync.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include "../scanlogger/scanlogger.h"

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

static int ctx_arp_sweep(syn_scan_ctx_t *ctx, const struct picker_settings *picker_cfg)
{
    if(!picker_cfg) return 0;
    if(picker_cfg->flags & PICKER_EXCLUDE_PRIVATE_RANGES)
    {
        return 0;
    }
    cidr_range_t target, this_device;
    if (!parse_cidr(&target, picker_cfg->cidr) ||
        route_interface_cidr(&ctx->route, &this_device) != 0)
        return 1;


    return arp_sweep(&target, &this_device, &ctx->arp_cache, 1000);
}

static void syn_scan_request_quit_va(syn_scan_ctx_t *ctx,
                                    syn_scan_quit_reason_t reason,
                                    const char *fmt, va_list ap)
{
    if (ctx == NULL || ctx->quit.event == NULL)
        return;

    AcquireSRWLockExclusive(&ctx->lock);
    if (WaitForSingleObject(ctx->quit.event, 0) != WAIT_OBJECT_0)
    {
        if (fmt) {
            ctx->quit.msg = strfv(fmt, ap);
        } else {
            ctx->quit.msg = NULL;
        }

        ctx->quit.reason = reason;
        SetEvent(ctx->quit.event);
    }
    ReleaseSRWLockExclusive(&ctx->lock);
}

void syn_scan_stop(syn_scan_ctx_t *ctx, syn_scan_quit_reason_t reason,
                   const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    syn_scan_request_quit_va(ctx, reason, fmt, ap);
    va_end(ap);
}

const char *syn_ctx_quit_reason_to_string(syn_scan_quit_reason_t reason)
{
    switch (reason) {
        case SYN_SCAN_QUIT_RX_DIED:       return "SYN_SCAN_QUIT_RX_DIED";
        case SYN_SCAN_QUIT_TX_DIED:       return "SYN_SCAN_QUIT_TX_DIED";
        case SYN_SCAN_QUIT_CTRL_C:        return "SYN_SCAN_QUIT_CTRL_C";
        case SYN_SCAN_QUIT_PICKER_ERROR_OCCURED: return "SYN_SCAN_QUIT_PICKER_ERROR_OCCURED";
        case SYN_SCAN_QUIT_TX_FINISHED:   return "SYN_SCAN_QUIT_TX_FINISHED";
        case SYN_SCAN_QUIT_REQUESTED:     return "SYN_SCAN_QUIT_REQUESTED";
        default:                          return "SYN_SCAN_QUIT_UNKNOWN";
    }
}

static uint32_t syn_scan_open_count(syn_scan_ctx_t *ctx)
{
    AcquireSRWLockShared(&ctx->open_popper_lock);
    scan_target_list_t *open_queue = ctx->open_queue ? ctx->open_queue : &ctx->open;
    uint32_t count = open_queue->len;
    ReleaseSRWLockShared(&ctx->open_popper_lock);
    return count;
}

void syn_scan_debug_shell(syn_scan_ctx_t *ctx)
{
    enum scan_logger_level prev_level = scan_logger_get_level();
    scan_logger_set_off();

    char line[64];
    printf("\n[dbg] Commands: i <tx|rx|quit|stats|all>, q\n");

    #define EV_STR(h) (!(h) ? "NULL" : (WaitForSingleObject((h), 0) == WAIT_OBJECT_0 ? "SIGNALED" : "UNSIGNALED"))

    while (1) {
        printf("dbg> ");
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin))
            break;

        line[strcspn(line, "\r\n")] = '\0';
        if (strcmp(line, "q") == 0 || strcmp(line, "quit") == 0 || line[0] == '\0') {
            break;
        }

        if (!ctx) {
            printf("ctx = NULL\n");
            continue;
        }

        if (strncmp(line, "i ", 2) == 0) {
            const char *arg = line + 2;
            while (*arg == ' ') arg++;

            if (strcmp(arg, "tx") == 0) {
                printf("tx_stop=%s  txth=%s\n", EV_STR(ctx->tx_stop), EV_STR(ctx->txth));
            } else if (strcmp(arg, "rx") == 0) {
                printf("rx_stop=%s  rxth=%s\n", EV_STR(ctx->rx_stop), EV_STR(ctx->rxth));
            } else if (strcmp(arg, "quit") == 0) {
                printf("quit.event=%s  reason=%s  msg=%s\n",
                       EV_STR(ctx->quit.event),
                       syn_ctx_quit_reason_to_string(ctx->quit.reason),
                       ctx->quit.msg ? ctx->quit.msg : "(null)");
            } else if (strcmp(arg, "stats") == 0) {
                printf("tx=%llu  rx=%llu  open=%u  alive=%u\n",
                       (unsigned long long)atomic_load_explicit(&ctx->stats.tx, memory_order_relaxed),
                       (unsigned long long)atomic_load_explicit(&ctx->stats.rx, memory_order_relaxed),
                       syn_scan_open_count(ctx), ctx->alive.len);
            } else if (strcmp(arg, "all") == 0) {
                printf("tx_stop=%s  txth=%s\n", EV_STR(ctx->tx_stop), EV_STR(ctx->txth));
                printf("rx_stop=%s  rxth=%s\n", EV_STR(ctx->rx_stop), EV_STR(ctx->rxth));
                printf("quit.event=%s  reason=%s  msg=%s\n",
                       EV_STR(ctx->quit.event),
                       syn_ctx_quit_reason_to_string(ctx->quit.reason),
                       ctx->quit.msg ? ctx->quit.msg : "(null)");
                printf("tx=%llu  rx=%llu  open=%u  alive=%u\n",
                       (unsigned long long)atomic_load_explicit(&ctx->stats.tx, memory_order_relaxed),
                       (unsigned long long)atomic_load_explicit(&ctx->stats.rx, memory_order_relaxed),
                       syn_scan_open_count(ctx), ctx->alive.len);
            } else {
                printf("Unknown target '%s' (use: tx, rx, quit, stats, all)\n", arg);
            }
        } else {
            printf("Commands: i <tx|rx|quit|stats|all>, q\n");
        }
    }

    #undef EV_STR
    scan_logger_set_level(prev_level);
}


static int syn_scan_wait_impl(syn_scan_ctx_t *ctx, SynScanWaitableComponent component, DWORD quit_timeout, DWORD tx_timeout, DWORD rx_timeout, DWORD replies_wait_ms)
{
    if (ctx == NULL) return 1;

    switch (component)
    {
        case SYN_SCAN_WAIT_QUIT:
            return WaitForSingleObject(ctx->quit.event, quit_timeout) == WAIT_OBJECT_0 ? 0 : 1;

        case SYN_SCAN_WAIT_TX:
            return WaitForSingleObject(ctx->txth, tx_timeout) == WAIT_OBJECT_0 ? 0 : 1;

        case SYN_SCAN_WAIT_RX:
            return WaitForSingleObject(ctx->rxth, rx_timeout) == WAIT_OBJECT_0 ? 0 : 1;

        case SYN_SCAN_WAIT_ALL:
            if (WaitForSingleObject(ctx->quit.event, quit_timeout) != WAIT_OBJECT_0)
                return 1;

            int use_ansi = scan_logger_output_is_terminal();
            const char *color = use_ansi
                ? ((ctx->quit.reason == SYN_SCAN_QUIT_TX_FINISHED) ? ANSI_GREEN : ANSI_YELLOW)
                : "";
            const char *reset = use_ansi ? ANSI_RESET : "";
            scan_logger_info_m(1, "\n%sQuit triggered (reason=%s, code=%d): %s%s", color, syn_ctx_quit_reason_to_string(ctx->quit.reason), ctx->quit.reason, ctx->quit.msg ? ctx->quit.msg : "", reset);

            SetEvent(ctx->tx_stop);
            syn_scan_tx_pause_wake(ctx);
            syn_scan_stop_picker(ctx);
            //scan_logger_info_m(1, "just set the tx stop event, will wait %lu milleseconds for tx thread now...", tx_timeout);
            if (WaitForSingleObject(ctx->txth, tx_timeout) != WAIT_OBJECT_0)
                return 1;
            //scan_logger_info_m(1, "tx just finished...");

            //if (rx_timeout > 0 && ctx->quit.reason == SYN_SCAN_QUIT_TX_FINISHED)
            //{
            //    scan_logger_info_m(1, "\nSleeping for up to %lums to give in flight replies a chance", replies_wait_ms);
            //
            //    ResetEvent(ctx->quit.event);
            //    if(WaitForSingleObject(ctx->quit.event, replies_wait_ms) == WAIT_OBJECT_0)
            //    {
            //        scan_logger_info_m(1, "\n%sQuit event triggered while waiting for inflight replies... (reason=%s, code=%d): %s%s", ANSI_YELLOW, syn_ctx_quit_reason_to_string(ctx->quit.reason), ctx->quit.reason, ctx->quit.msg ? ctx->quit.msg : "", ANSI_RESET);
            //    }
            //}
            if (WaitForSingleObject(ctx->rx_stop, 0) == WAIT_OBJECT_0)
                return WaitForSingleObject(ctx->rxth, rx_timeout) == WAIT_OBJECT_0 ? 0 : 1;

            scan_logger_info_m(1, "\nSleeping for up to %lums to give in flight replies a chance", replies_wait_ms);

            ResetEvent(ctx->quit.event);
            if(WaitForSingleObject(ctx->quit.event, replies_wait_ms) == WAIT_OBJECT_0)
            {
                int use_ansi = scan_logger_output_is_terminal();
                scan_logger_info_m(1, "\n%sQuit event triggered while waiting for inflight replies... (reason=%s, code=%d): %s%s", use_ansi ? ANSI_YELLOW : "", syn_ctx_quit_reason_to_string(ctx->quit.reason), ctx->quit.reason, ctx->quit.msg ? ctx->quit.msg : "", use_ansi ? ANSI_RESET : "");
            }

            SetEvent(ctx->rx_stop);
            //scan_logger_info_m(1, "just set the ex stop event...will wait %lums for rx thread now", rx_timeout);
            //syn_scan_debug_shell(ctx);
            return WaitForSingleObject(ctx->rxth, rx_timeout) == WAIT_OBJECT_0 ? 0 : 1;
            //scan_logger_info_m(1, "just finished waiting for rx thread, wait() will return to main() now...");
        default:
            return 1;
    }
}

int syn_scan_wait(syn_scan_ctx_t *ctx, SynScanWaitableComponent component,
                  DWORD quit_timeout, DWORD tx_timeout, DWORD rx_timeout,
                  DWORD replies_wait_ms)
{
    if (ctx == NULL || InterlockedCompareExchange(&ctx->clearing, 0, 0) != 0 ||
        InterlockedCompareExchange(&ctx->wait_active, 1, 0) != 0)
        return 1;
    if (InterlockedCompareExchange(&ctx->clearing, 0, 0) != 0) {
        InterlockedExchange(&ctx->wait_active, 0);
        return 1;
    }
    int result = syn_scan_wait_impl(ctx, component, quit_timeout, tx_timeout,
                                    rx_timeout, replies_wait_ms);
    InterlockedExchange(&ctx->wait_active, 0);
    return result;
}

typedef struct {
    syn_scan_ctx_t *ctx;
    SynScanWaitableComponent component;
    DWORD quit_timeout;
    DWORD tx_timeout;
    DWORD rx_timeout;
    DWORD replies_wait_ms;
} syn_scan_wait_args_t;

static DWORD WINAPI syn_scan_wait_worker(LPVOID user_data)
{
    syn_scan_wait_args_t *args = (syn_scan_wait_args_t *)user_data;
    if (!args)
        return 1;

    int rc = syn_scan_wait(args->ctx, args->component,
                           args->quit_timeout, args->tx_timeout,
                           args->rx_timeout, args->replies_wait_ms);
    free(args);
    return (DWORD)rc;
}

HANDLE syn_scan_wait_async(syn_scan_ctx_t *ctx,
                           SynScanWaitableComponent component,
                           DWORD quit_timeout,
                           DWORD tx_timeout,
                           DWORD rx_timeout,
                           DWORD replies_wait_ms)
{
    if (!ctx)
        return NULL;

    syn_scan_wait_args_t *args = (syn_scan_wait_args_t *)malloc(sizeof(*args));
    if (!args)
        return NULL;

    *args = (syn_scan_wait_args_t){
        .ctx = ctx,
        .component = component,
        .quit_timeout = quit_timeout,
        .tx_timeout = tx_timeout,
        .rx_timeout = rx_timeout,
        .replies_wait_ms = replies_wait_ms
    };

    HANDLE thread = CreateThread(NULL, 0, syn_scan_wait_worker, args, 0, NULL);
    if (!thread)
        free(args);
    return thread;
}

int syn_scan_format_config(const syn_scan_ctx_t *ctx, char *out, uint32_t cap)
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
        (unsigned)ctx->options.packet.src_port,
        (unsigned)ctx->options.pps,
        (unsigned)ctx->options.tick_ms);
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

    InterlockedExchange(&ctx->clearing, 1);
    if (ctx->quit.event != NULL)
        syn_scan_stop(ctx, SYN_SCAN_QUIT_REQUESTED, "Context is clearing");
    if (ctx->tx_stop != NULL)
        SetEvent(ctx->tx_stop);
    if (ctx->rx_stop != NULL)
        SetEvent(ctx->rx_stop);
    syn_scan_tx_pause_wake(ctx);
    syn_scan_stop_picker(ctx);
    if (ctx->txth != NULL)
        WaitForSingleObject(ctx->txth, INFINITE);
    if (ctx->rxth != NULL)
        WaitForSingleObject(ctx->rxth, INFINITE);
    while (InterlockedCompareExchange(&ctx->wait_active, 0, 0) != 0)
        Sleep(1);

    if (ctx->txth)       CloseHandle(ctx->txth);
    if (ctx->rxth)       CloseHandle(ctx->rxth);
    if (ctx->tx_stop)    CloseHandle(ctx->tx_stop);
    if (ctx->tx_paused)  CloseHandle(ctx->tx_paused);
    if (ctx->rx_stop)    CloseHandle(ctx->rx_stop);
    if (ctx->quit.event) CloseHandle(ctx->quit.event);

    free(ctx->quit.msg);
    free(ctx->options.cidr);
    free(ctx->options.ports);
    free((void *)ctx->options.packet.key);
    stl_frees(&ctx->open);
    stl_frees(&ctx->alive);
    portlist_clear(&ctx->ports);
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

    portlist_push(&ctx->ports, port);
    return 0;
}


void picker_settings_init(struct picker_settings *settings, char *cidr,
                          uint32_t bucket_width, uint32_t cooldown_ms,
                          picker_flags_t flags, portlist_t *ports,
                          picker_beol_cb_t beol_cb, void *beol_userdata)
{
    if (settings == NULL)
        return;

    settings->cidr = cidr;
    settings->bucket_width = bucket_width;
    settings->cooldown = cooldown_ms;
    settings->flags = flags;
    settings->ports = ports;
    settings->beol_cb = beol_cb;
    settings->beol_userdata = beol_userdata;
}



uint32_t render_open_ports_buf(syn_scan_ctx_t *ctx, char *out, uint32_t cap)
{
    if (!ctx || !out || cap == 0) {
        return 0;
    }

    uint32_t offset = 0;
    out[0] = '\0';

    AcquireSRWLockExclusive(&ctx->open_popper_lock);
    scan_target_list_t *open_queue = ctx->open_queue ? ctx->open_queue : &ctx->open;
    const scan_target_t *res = stl_getlast(open_queue);
    while (res != NULL) {
        char ip_str[INET_ADDRSTRLEN] = {0};
        inet_ntop(AF_INET, res->ip, ip_str, sizeof(ip_str));

        if (offset < cap) {
            int written = snprintf(out + offset, cap - offset, "OPEN -> %s:%u\n", ip_str, res->port);
            if (written > 0) {
                offset += (uint32_t)written < (cap - offset) ? (uint32_t)written : (cap - offset - 1);
            }
        }

        if (res == open_queue->targets)
            break;
        --res;
    }
    ReleaseSRWLockExclusive(&ctx->open_popper_lock);

    return offset;
}

char *scanner_ext_render_open_ports(syn_scan_ctx_t *ctx)
{
    if (ctx == NULL)
        return NULL;

    AcquireSRWLockShared(&ctx->open_popper_lock);
    scan_target_list_t *open_queue = ctx->open_queue ? ctx->open_queue : &ctx->open;
    uint32_t cap = open_queue->len * 32u + 1u;
    ReleaseSRWLockShared(&ctx->open_popper_lock);
    char *out = (char *)malloc(cap);
    if (out == NULL)
        return NULL;
    render_open_ports_buf(ctx, out, cap);
    return out;
}

bool syn_scan_consume_target(syn_scan_ctx_t *ctx, scan_target_t *out)
{
    if (ctx == NULL || out == NULL)
        return false;

    AcquireSRWLockExclusive(&ctx->open_popper_lock);
    scan_target_list_t *open_queue = ctx->open_queue ? ctx->open_queue : &ctx->open;
    bool result = stl_pop(open_queue, out) == 0;
    ReleaseSRWLockExclusive(&ctx->open_popper_lock);
    return result;
}

void syn_scan_settings_init(syn_scan_settings_t *settings, uint32_t pps,
                            uint32_t tick_ms)
{
    if (settings == NULL)
        return;

    settings->pps = pps;
    settings->tick_ms = tick_ms;
    settings->stat_dashboard = 0;
    settings->stat_update_interval_ms = 100;
    settings->tx_batch_pkts = 4096;
    settings->open_target_cb = NULL;
    settings->ot_cb_userdata = NULL;
}

int syn_scan_init_ctx(syn_scan_ctx_t *ctx, const struct picker_settings *picker_cfg, const syn_scan_options_t *cfg, const syn_scan_settings_t *settings)
{
    if (!ctx || !picker_cfg || !picker_cfg->cidr || !picker_cfg->ports ||
        !cfg || !settings)
    {
        return 1;
    }

    int route_is_custom = ctx->route_is_custom;
    struct route_t configured_route = ctx->route;
    scan_target_list_t *configured_queue = ctx->open_queue;
    if (configured_queue == &ctx->open)
        configured_queue = NULL;

    memset(ctx, 0, sizeof(*ctx));
    if (route_is_custom) {
        ctx->route = configured_route;
        ctx->route_is_custom = 1;
    }
    ctx->open_queue = configured_queue;

    ctx->options.packet = *cfg;
    ctx->options.packet.key_len = 32;
    ctx->options.packet.key = (const uint8_t *)malloc(ctx->options.packet.key_len);
    if (!ctx->options.packet.key)
        goto fail;
    if (RAND_bytes((uint8_t *)ctx->options.packet.key, (int)ctx->options.packet.key_len) != 1) {
        scan_logger_error("Failed to generate scanner cookie key.");
        goto fail;
    }
    ctx->options.pps = settings->pps;
    ctx->options.tick_ms = settings->tick_ms;
    ctx->options.stat_dashboard = settings->stat_dashboard;
    ctx->options.stat_update_interval_ms = settings->stat_update_interval_ms;
    ctx->options.tx_batch_pkts = settings->tx_batch_pkts;
    ctx->options.open_target_cb = settings->open_target_cb;
    ctx->options.open_target_userdata = settings->ot_cb_userdata;
    ctx->stats    = syn_scan_stat_init();
    InitializeSRWLock(&ctx->lock);
    InitializeSRWLock(&ctx->open_popper_lock);
    InitializeSRWLock(&ctx->tx_pause_lock);
    InitializeSRWLock(&ctx->picker_stop_lock);
    InitializeConditionVariable(&ctx->open_target_found);
    InitializeConditionVariable(&ctx->tx_pause_changed);

    //picker_set_bucket_width(&ctx->picker, picker_cfg->bucket_width);
    // commented this out because the picker has algo to populate them automatically...
    if(picker_cfg->cooldown > 0) picker_set_cooldown(&ctx->picker, picker_cfg->cooldown);
    if (

        picker_set_cidr(&ctx->picker, picker_cfg->cidr) != PICKER_OK
        ||
        picker_set_ports(&ctx->picker, picker_cfg->ports->items, (uint32_t)picker_cfg->ports->len) != PICKER_OK
        ||
        picker_set_flags(&ctx->picker, picker_cfg->flags) != PICKER_OK
        ||
        (picker_cfg->beol_cb != NULL && picker_add_beol_cb(&ctx->picker, picker_cfg->beol_cb, picker_cfg->beol_userdata) != PICKER_OK)
        ||
        picker_init(&ctx->picker) != PICKER_OK

    )
    {
        goto fail;
    }

    if (!ctx->route_is_custom && !route_load(&ctx->route))
    {
        goto fail;
    }



    if (arp_cache_init(&ctx->arp_cache, 256) != 0) {
        scan_logger_error("Failed to initialize ARP cache");
        goto fail;
    }


    if (ctx_arp_sweep(ctx, picker_cfg) != 0) {
        scan_logger_error("ARP sweep failed for %s", picker_cfg->cidr);
        goto fail;
    }


    if (scan_target_hashset_init(&ctx->seen, 65535) != 0 || scan_target_hashset_init(&ctx->covered, 65535) != 0)
    {
        goto fail;
    }

    uint32_t tick_ms = settings->tick_ms ? settings->tick_ms : 10;
    rate_throttle_init(&ctx->rate, settings->pps, tick_ms);

    if (ctx->open_queue) {
        if ((ctx->open_queue->len != 0) ||
            (ctx->open_queue->cap != 0 && ctx->open_queue->targets == NULL) ||
            (ctx->open_queue->len > ctx->open_queue->cap))
            goto fail;
    } else {
        if (stl_inits(&ctx->open, 64) != 0)
            goto fail;
        ctx->open_queue = &ctx->open;
    }

    if (stl_inits(&ctx->alive, 64) != 0)
    {
        goto fail;
    }

    ctx->tx_stop    = CreateEvent(NULL, TRUE, FALSE, NULL);
    ctx->tx_paused  = CreateEvent(NULL, TRUE, FALSE, NULL);
    ctx->rx_stop    = CreateEvent(NULL, TRUE, FALSE, NULL);
    ctx->quit.event = CreateEvent(NULL, TRUE, FALSE, NULL);

    if (!ctx->tx_stop || !ctx->tx_paused || !ctx->rx_stop || !ctx->quit.event)
    {
        goto fail;
    }

    //seed our precious stupid fnv syn cookie hashser
    fnv_init_seed(ctx->options.packet.key, ctx->options.packet.key_len);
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

int syn_scan_init_ctx_flat(
    syn_scan_ctx_t *ctx,
    const char *cidr,
    const char *ports,
    const uint32_t cooldown_ms,
    picker_flags_t flags,
    uint16_t src_port,
    uint32_t pps,
    uint32_t tick_ms,
    int stat_dashboard,
    uint32_t stat_update_interval_ms,
    uint32_t tx_batch_pkts,
    picker_beol_cb_t beol_cb,
    void *beol_userdata,
    syn_scan_open_target_cb_t open_target_cb,
    void *ot_cb_userdata)
{
    if (!ctx || !cidr || !ports)
        return 1;

    portlist_t port_list = {0};
    if (portlist_init(&port_list, 16) != 0 || portlist_parse(&port_list, ports, 65535u) != 0) {
        portlist_clear(&port_list);
        scan_logger_error("Invalid port specification: %s", ports);
        return 1;
    }

    struct route_t route;
    if (ctx->route_is_custom) {
        route = ctx->route;
    } else if (!route_load(&route)) {
        portlist_clear(&port_list);
        scan_logger_error("No active Ethernet route with a reachable gateway found.");
        return 1;
    }

    struct picker_settings picker_cfg;
    picker_settings_init(&picker_cfg, (char *)cidr, 0, cooldown_ms, flags, &port_list, beol_cb, beol_userdata);

    syn_scan_options_t packet_cfg;
    syn_options_init(&packet_cfg, &route, src_port);

    syn_scan_settings_t settings;
    syn_scan_settings_init(&settings, pps, tick_ms);
    settings.stat_dashboard = stat_dashboard != 0;
    settings.stat_update_interval_ms = stat_update_interval_ms;
    settings.tx_batch_pkts = tx_batch_pkts;
    settings.open_target_cb = open_target_cb;
    settings.ot_cb_userdata = ot_cb_userdata;

    int rc = syn_scan_init_ctx(ctx, &picker_cfg, &packet_cfg, &settings);
    portlist_clear(&port_list);
    return rc;
}
