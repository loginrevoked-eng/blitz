#include "methods.h"
#include "methods_internal.h"

#include <stdlib.h>
#include <string.h>

#include "builder.h"

void syn_scan_stop_picker(syn_scan_ctx_t *ctx)
{
    if (ctx == NULL)
        return;
    AcquireSRWLockExclusive(&ctx->picker_stop_lock);
    picker_stop(&ctx->picker);
    ReleaseSRWLockExclusive(&ctx->picker_stop_lock);
}

static int context_has_started(const syn_scan_ctx_t *ctx)
{
    return ctx->txth != NULL || ctx->rxth != NULL || ctx->tx_stop != NULL ||
           ctx->rx_stop != NULL || ctx->quit.event != NULL || ctx->picker.state != NULL;
}

int syn_scan_ctx_use_route(syn_scan_ctx_t *ctx, const syn_scan_route_t *route)
{
    if (ctx == NULL || route == NULL || route->if_name[0] == '\0' ||
        context_has_started(ctx))
        return 1;

    ctx->route = *route;
    ctx->route_is_custom = 1;
    return 0;
}

int syn_scan_use_queue(syn_scan_ctx_t *ctx, syn_scan_target_list_t *queue)
{
    if (ctx == NULL || context_has_started(ctx))
        return 1;
    if (queue != NULL && ((queue->len != 0) ||
        (queue->cap != 0 && queue->targets == NULL) || queue->len > queue->cap))
        return 1;

    ctx->open_queue = queue;
    return 0;
}

void syn_scan_abort(syn_scan_ctx_t *ctx)
{
    if (ctx == NULL || ctx->quit.event == NULL)
        return;

    syn_scan_stop(ctx, SYN_SCAN_QUIT_REQUESTED, "Scan aborted");
    if (ctx->tx_stop != NULL)
        SetEvent(ctx->tx_stop);
    if (ctx->rx_stop != NULL)
        SetEvent(ctx->rx_stop);
    syn_scan_tx_pause_wake(ctx);
    syn_scan_stop_picker(ctx);
}

int syn_scan_pause_tx(syn_scan_ctx_t *ctx)
{
    if (ctx == NULL || ctx->txth == NULL || ctx->tx_paused == NULL ||
        ctx->tx_stop == NULL)
        return 1;
    if (WaitForSingleObject(ctx->txth, 0) == WAIT_OBJECT_0)
        return 1;

    AcquireSRWLockExclusive(&ctx->tx_pause_lock);
    if (ctx->tx_is_paused) {
        ReleaseSRWLockExclusive(&ctx->tx_pause_lock);
    } else {
        ResetEvent(ctx->tx_paused);
        ctx->tx_is_paused = 1;
        ReleaseSRWLockExclusive(&ctx->tx_pause_lock);
    }

    HANDLE handles[] = { ctx->tx_paused, ctx->txth };
    DWORD result = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
    return result == WAIT_OBJECT_0 ? 0 : 1;
}

int syn_scan_resume_tx(syn_scan_ctx_t *ctx)
{
    if (ctx == NULL || ctx->tx_paused == NULL || ctx->tx_stop == NULL)
        return 1;

    AcquireSRWLockExclusive(&ctx->tx_pause_lock);
    ctx->tx_is_paused = 0;
    ResetEvent(ctx->tx_paused);
    WakeAllConditionVariable(&ctx->tx_pause_changed);
    ReleaseSRWLockExclusive(&ctx->tx_pause_lock);
    return 0;
}

int syn_scan_tx_pause_point(syn_scan_ctx_t *ctx)
{
    if (ctx == NULL || ctx->tx_stop == NULL)
        return 1;

    AcquireSRWLockExclusive(&ctx->tx_pause_lock);
    while (ctx->tx_is_paused && WaitForSingleObject(ctx->tx_stop, 0) != WAIT_OBJECT_0) {
        SetEvent(ctx->tx_paused);
        if (!SleepConditionVariableSRW(&ctx->tx_pause_changed,
                                       &ctx->tx_pause_lock, INFINITE, 0)) {
            ReleaseSRWLockExclusive(&ctx->tx_pause_lock);
            syn_scan_stop(ctx, SYN_SCAN_QUIT_TX_DIED, "TX pause wait failed");
            return 1;
        }
    }
    int stopped = WaitForSingleObject(ctx->tx_stop, 0) == WAIT_OBJECT_0;
    ReleaseSRWLockExclusive(&ctx->tx_pause_lock);
    return stopped;
}

void syn_scan_tx_pause_wake(syn_scan_ctx_t *ctx)
{
    if (ctx == NULL)
        return;

    AcquireSRWLockExclusive(&ctx->tx_pause_lock);
    WakeAllConditionVariable(&ctx->tx_pause_changed);
    ReleaseSRWLockExclusive(&ctx->tx_pause_lock);
}

bool syn_scan_queue_empty(syn_scan_ctx_t *ctx)
{
    if (ctx == NULL)
        return true;

    AcquireSRWLockShared(&ctx->open_popper_lock);
    syn_scan_target_list_t *queue = ctx->open_queue ? ctx->open_queue : &ctx->open;
    bool empty = queue->len == 0;
    ReleaseSRWLockShared(&ctx->open_popper_lock);
    return empty;
}

uint64_t syn_scan_calculate_epps(syn_scan_ctx_t *ctx)
{
    if (ctx == NULL)
        return 0;
    rate_throttle_calculate_epps(&ctx->rate);
    return rate_throttle_get_epps(&ctx->rate);
}

static char *copy_string(const char *value)
{
    if (value == NULL)
        return NULL;
    size_t size = strlen(value) + 1;
    char *copy = (char *)malloc(size);
    if (copy != NULL)
        memcpy(copy, value, size);
    return copy;
}

static uint8_t *copy_bytes(const uint8_t *value, size_t size)
{
    if (value == NULL || size == 0)
        return NULL;
    uint8_t *copy = (uint8_t *)malloc(size);
    if (copy != NULL)
        memcpy(copy, value, size);
    return copy;
}

#define ADD_BUILDER(call) do { if ((call) != SYN_SCAN_BUILDER_OK) goto fail; } while (0)

int syn_scan_restart(syn_scan_ctx_t *ctx)
{
    if (ctx == NULL || ctx->options.cidr == NULL || ctx->options.ports == NULL ||
        ctx->options.packet.key == NULL || ctx->options.packet.key_len == 0 ||
        ctx->txth == NULL || ctx->rxth == NULL)
        return 1;

    syn_scan_options previous = ctx->options;
    char *cidr = copy_string(previous.cidr);
    char *ports = copy_string(previous.ports);
    uint8_t *key = copy_bytes(previous.packet.key, previous.packet.key_len);
    if (cidr == NULL || ports == NULL || key == NULL) {
        free(cidr);
        free(ports);
        free(key);
        return 1;
    }

    struct route_t route = ctx->route;
    syn_scan_target_list_t *external_queue =
        ctx->open_queue != NULL && ctx->open_queue != &ctx->open
            ? ctx->open_queue : NULL;

    syn_scan_stop(ctx, SYN_SCAN_QUIT_REQUESTED, "Scan restart requested");
    if (syn_scan_wait(ctx, SYN_SCAN_WAIT_ALL, INFINITE, INFINITE, INFINITE, 0) != 0) {
        free(cidr);
        free(ports);
        free(key);
        return 1;
    }

    syn_scan_ctx_clear(ctx);
    if (external_queue != NULL) {
        external_queue->len = 0;
        if (syn_scan_use_queue(ctx, external_queue) != 0)
            goto fail;
    }
    if (syn_scan_ctx_use_route(ctx, &route) != 0)
        goto fail;

    ADD_BUILDER(syn_scan_options_init(&ctx->options));
    ADD_BUILDER(syn_scan_add_cidr(&ctx->options, cidr));
    ADD_BUILDER(syn_scan_add_ports(&ctx->options, ports));
    ADD_BUILDER(syn_scan_add_cooldown_ms(&ctx->options, previous.cooldown_ms));
    ADD_BUILDER(syn_scan_add_flags(&ctx->options, previous.flags));
    ADD_BUILDER(syn_scan_add_src_port(&ctx->options, previous.packet.src_port));
    ADD_BUILDER(syn_scan_add_key(&ctx->options, key, previous.packet.key_len));
    ADD_BUILDER(syn_scan_add_pps(&ctx->options, previous.pps));
    ADD_BUILDER(syn_scan_add_tick_ms(&ctx->options, previous.tick_ms));
    ADD_BUILDER(syn_scan_add_stat_dashboard(&ctx->options, previous.stat_dashboard));
    ADD_BUILDER(syn_scan_add_stat_update_interval_ms(
        &ctx->options, previous.stat_update_interval_ms));
    ADD_BUILDER(syn_scan_add_tx_batch_pkts(&ctx->options, previous.tx_batch_pkts));
    if (previous.beol_cb != NULL)
        ADD_BUILDER(syn_scan_add_beol_callback(
            &ctx->options, previous.beol_cb, previous.beol_userdata));
    if (previous.open_target_cb != NULL)
        ADD_BUILDER(syn_scan_add_open_target_callback(
            &ctx->options, previous.open_target_cb, previous.open_target_userdata));

    ADD_BUILDER(syn_scan_start(ctx));
    free(cidr);
    free(ports);
    free(key);
    return 0;

fail:
    free(cidr);
    free(ports);
    free(key);
    syn_scan_ctx_clear(ctx);
    return 1;
}

#undef ADD_BUILDER
