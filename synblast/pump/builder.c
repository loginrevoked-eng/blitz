#include "builder.h"
#include "ctx.h"

#include <stdlib.h>
#include <string.h>

#define OPTIONS_MAGIC 0x53434F50u
#define OPTIONS_CONFIGURING 1u
#define OPTIONS_STARTED 2u

enum {
    SET_CIDR = 1ull << 0,
    SET_PORTS = 1ull << 1,
    SET_COOLDOWN = 1ull << 2,
    SET_FLAGS = 1ull << 3,
    SET_SRC_PORT = 1ull << 4,
    SET_KEY = 1ull << 5,
    SET_PPS = 1ull << 6,
    SET_TICK = 1ull << 7,
    SET_DASHBOARD = 1ull << 8,
    SET_STAT_INTERVAL = 1ull << 9,
    SET_BATCH = 1ull << 10,
    SET_BEOL = 1ull << 11,
    SET_OPEN_CALLBACK = 1ull << 12
};

#define REQUIRED_OPTIONS (SET_CIDR | SET_PORTS | SET_SRC_PORT | SET_KEY | SET_PPS | SET_TICK)

static syn_scan_builder_result_t options_ready(syn_scan_options *options, uint64_t field)
{
    if (!options || options->_magic != OPTIONS_MAGIC || options->_self != options)
        return SYN_SCAN_BUILDER_INVALID_STATE;
    if (options->_state != OPTIONS_CONFIGURING)
        return SYN_SCAN_BUILDER_ALREADY_STARTED;
    if (options->_set_mask & field)
        return SYN_SCAN_BUILDER_ALREADY_SET;
    return SYN_SCAN_BUILDER_OK;
}

static char *copy_string(const char *value)
{
    size_t len = strlen(value) + 1;
    char *copy = (char *)malloc(len);
    if (copy)
        memcpy(copy, value, len);
    return copy;
}

syn_scan_builder_result_t syn_scan_options_init(syn_scan_options *options)
{
    if (!options)
        return SYN_SCAN_BUILDER_INVALID_ARGUMENT;
    if (options->_magic == OPTIONS_MAGIC)
        return SYN_SCAN_BUILDER_INVALID_STATE;

    memset(options, 0, sizeof(*options));
    options->_magic = OPTIONS_MAGIC;
    options->_state = OPTIONS_CONFIGURING;
    options->_self = options;
    options->stat_update_interval_ms = 100;
    options->tx_batch_pkts = 4096;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_add_cidr(syn_scan_options *options, const char *cidr)
{
    syn_scan_builder_result_t rc = options_ready(options, SET_CIDR);
    if (rc != SYN_SCAN_BUILDER_OK)
        return rc;
    if (!cidr || !*cidr)
        return SYN_SCAN_BUILDER_INVALID_ARGUMENT;
    options->cidr = copy_string(cidr);
    if (!options->cidr)
        return SYN_SCAN_BUILDER_OUT_OF_MEMORY;
    options->_set_mask |= SET_CIDR;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_add_ports(syn_scan_options *options, const char *ports)
{
    syn_scan_builder_result_t rc = options_ready(options, SET_PORTS);
    if (rc != SYN_SCAN_BUILDER_OK)
        return rc;
    if (!ports || !*ports)
        return SYN_SCAN_BUILDER_INVALID_ARGUMENT;
    options->ports = copy_string(ports);
    if (!options->ports)
        return SYN_SCAN_BUILDER_OUT_OF_MEMORY;
    options->_set_mask |= SET_PORTS;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_add_cooldown_ms(syn_scan_options *options, uint32_t value)
{
    syn_scan_builder_result_t rc = options_ready(options, SET_COOLDOWN);
    if (rc != SYN_SCAN_BUILDER_OK) return rc;
    options->cooldown_ms = value;
    options->_set_mask |= SET_COOLDOWN;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_add_flags(syn_scan_options *options, picker_flags_t value)
{
    syn_scan_builder_result_t rc = options_ready(options, SET_FLAGS);
    if (rc != SYN_SCAN_BUILDER_OK) return rc;
    if (((unsigned)value & ~(unsigned)PICKER_EXCLUDE_PRIVATE_RANGES) != 0)
        return SYN_SCAN_BUILDER_INVALID_ARGUMENT;
    options->flags = value;
    options->_set_mask |= SET_FLAGS;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_add_src_port(syn_scan_options *options, uint16_t value)
{
    syn_scan_builder_result_t rc = options_ready(options, SET_SRC_PORT);
    if (rc != SYN_SCAN_BUILDER_OK) return rc;
    if (value == 0) return SYN_SCAN_BUILDER_INVALID_ARGUMENT;
    options->packet.src_port = value;
    options->_set_mask |= SET_SRC_PORT;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_add_key(syn_scan_options *options,
                                            const uint8_t *key, size_t key_len)
{
    syn_scan_builder_result_t rc = options_ready(options, SET_KEY);
    if (rc != SYN_SCAN_BUILDER_OK) return rc;
    if (!key || key_len == 0) return SYN_SCAN_BUILDER_INVALID_ARGUMENT;
    options->packet.key = (const uint8_t *)malloc(key_len);
    if (!options->packet.key) return SYN_SCAN_BUILDER_OUT_OF_MEMORY;
    memcpy((uint8_t *)options->packet.key, key, key_len);
    options->packet.key_len = key_len;
    options->_set_mask |= SET_KEY;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_add_pps(syn_scan_options *options, uint32_t value)
{
    syn_scan_builder_result_t rc = options_ready(options, SET_PPS);
    if (rc != SYN_SCAN_BUILDER_OK) return rc;
    if (value == 0) return SYN_SCAN_BUILDER_INVALID_ARGUMENT;
    options->pps = value;
    options->_set_mask |= SET_PPS;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_add_tick_ms(syn_scan_options *options, uint32_t value)
{
    syn_scan_builder_result_t rc = options_ready(options, SET_TICK);
    if (rc != SYN_SCAN_BUILDER_OK) return rc;
    if (value == 0) return SYN_SCAN_BUILDER_INVALID_ARGUMENT;
    options->tick_ms = value;
    options->_set_mask |= SET_TICK;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_add_stat_dashboard(syn_scan_options *options, int enabled)
{
    syn_scan_builder_result_t rc = options_ready(options, SET_DASHBOARD);
    if (rc != SYN_SCAN_BUILDER_OK) return rc;
    options->stat_dashboard = enabled != 0;
    options->_set_mask |= SET_DASHBOARD;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_add_stat_update_interval_ms(syn_scan_options *options,
                                                                 uint32_t value)
{
    syn_scan_builder_result_t rc = options_ready(options, SET_STAT_INTERVAL);
    if (rc != SYN_SCAN_BUILDER_OK) return rc;
    options->stat_update_interval_ms = value;
    options->_set_mask |= SET_STAT_INTERVAL;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_add_tx_batch_pkts(syn_scan_options *options,
                                                      uint32_t value)
{
    syn_scan_builder_result_t rc = options_ready(options, SET_BATCH);
    if (rc != SYN_SCAN_BUILDER_OK) return rc;
    if (value == 0) return SYN_SCAN_BUILDER_INVALID_ARGUMENT;
    options->tx_batch_pkts = value;
    options->_set_mask |= SET_BATCH;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_add_beol_callback(syn_scan_options *options,
                                                      picker_beol_cb_t callback,
                                                      void *userdata)
{
    syn_scan_builder_result_t rc = options_ready(options, SET_BEOL);
    if (rc != SYN_SCAN_BUILDER_OK) return rc;
    if (!callback) return SYN_SCAN_BUILDER_INVALID_ARGUMENT;
    options->beol_cb = callback;
    options->beol_userdata = userdata;
    options->_set_mask |= SET_BEOL;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_add_open_target_callback(syn_scan_options *options,
                                                              syn_scan_open_target_cb_t callback,
                                                              void *userdata)
{
    syn_scan_builder_result_t rc = options_ready(options, SET_OPEN_CALLBACK);
    if (rc != SYN_SCAN_BUILDER_OK) return rc;
    if (!callback) return SYN_SCAN_BUILDER_INVALID_ARGUMENT;
    options->open_target_cb = callback;
    options->open_target_userdata = userdata;
    options->_set_mask |= SET_OPEN_CALLBACK;
    return SYN_SCAN_BUILDER_OK;
}

syn_scan_builder_result_t syn_scan_start(syn_scan_ctx_t *ctx)
{
    if (!ctx)
        return SYN_SCAN_BUILDER_INVALID_ARGUMENT;
    syn_scan_options *options = &ctx->options;
    if (options->_magic != OPTIONS_MAGIC || options->_self != options)
        return SYN_SCAN_BUILDER_INVALID_STATE;
    if (options->_state == OPTIONS_STARTED)
        return SYN_SCAN_BUILDER_ALREADY_STARTED;
    if (options->_state != OPTIONS_CONFIGURING)
        return SYN_SCAN_BUILDER_INVALID_STATE;
    if (ctx->txth || ctx->rxth || ctx->tx_stop || ctx->rx_stop || ctx->quit.event)
        return SYN_SCAN_BUILDER_INVALID_STATE;
    if ((options->_set_mask & REQUIRED_OPTIONS) != REQUIRED_OPTIONS)
        return SYN_SCAN_BUILDER_MISSING_REQUIRED;

    syn_scan_options staged = *options;
    int rc = syn_scan_init_ctx_flat(
        ctx, staged.cidr, staged.ports, staged.cooldown_ms,
        staged.flags, staged.packet.src_port, staged.packet.key, staged.packet.key_len,
        staged.pps, staged.tick_ms, staged.stat_dashboard,
        staged.stat_update_interval_ms, staged.tx_batch_pkts,
        staged.beol_cb, staged.beol_userdata,
        staged.open_target_cb, staged.open_target_userdata);
    if (rc != 0) {
        if (ctx->options._magic != OPTIONS_MAGIC) {
            ctx->options = staged;
            ctx->options._self = &ctx->options;
        }
        return SYN_SCAN_BUILDER_START_FAILED;
    }

    free((void *)staged.packet.key);
    ctx->options._magic = OPTIONS_MAGIC;
    ctx->options._state = OPTIONS_STARTED;
    ctx->options._set_mask = staged._set_mask;
    ctx->options._self = &ctx->options;
    ctx->options.cidr = staged.cidr;
    ctx->options.ports = staged.ports;
    ctx->options.cooldown_ms = staged.cooldown_ms;
    ctx->options.flags = staged.flags;
    return SYN_SCAN_BUILDER_OK;
}
