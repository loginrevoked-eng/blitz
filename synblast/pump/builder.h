#ifndef SYNBLAST_PUMP_BUILDER_H
#define SYNBLAST_PUMP_BUILDER_H

#include <stddef.h>
#include <stdint.h>

#include "../packet/config.h"
#include "../picker/picker.h"

struct SynScanCtx;

/* addr is passed in network byte order. */
typedef void (*syn_scan_open_target_cb_t)(uint32_t addr, uint16_t port, void *userdata);

typedef enum {
    SYN_SCAN_BUILDER_OK = 0,
    SYN_SCAN_BUILDER_INVALID_ARGUMENT,
    SYN_SCAN_BUILDER_INVALID_STATE,
    SYN_SCAN_BUILDER_ALREADY_SET,
    SYN_SCAN_BUILDER_MISSING_REQUIRED,
    SYN_SCAN_BUILDER_OUT_OF_MEMORY,
    SYN_SCAN_BUILDER_ALREADY_STARTED,
    SYN_SCAN_BUILDER_START_FAILED
} syn_scan_builder_result_t;

/* Initialize ctx->options after zero-initializing ctx. Do not copy options. */
typedef struct syn_scan_options {
    uint32_t _magic;
    uint32_t _state;
    uint64_t _set_mask;
    const void *_self;

    char *cidr;
    char *ports;
    uint32_t cooldown_ms;
    picker_flags_t flags;
    syn_scan_options_t packet;
    uint32_t pps;
    uint32_t tick_ms;
    int stat_dashboard;
    uint32_t stat_update_interval_ms;
    uint32_t tx_batch_pkts;
    picker_beol_cb_t beol_cb;
    void *beol_userdata;
    syn_scan_open_target_cb_t open_target_cb;
    void *open_target_userdata;
} syn_scan_options;

syn_scan_builder_result_t syn_scan_options_init(syn_scan_options *options);

syn_scan_builder_result_t syn_scan_add_cidr(syn_scan_options *options, const char *cidr);
syn_scan_builder_result_t syn_scan_add_ports(syn_scan_options *options, const char *ports);
syn_scan_builder_result_t syn_scan_add_cooldown_ms(syn_scan_options *options, uint32_t cooldown_ms);
syn_scan_builder_result_t syn_scan_add_flags(syn_scan_options *options, picker_flags_t flags);
syn_scan_builder_result_t syn_scan_add_src_port(syn_scan_options *options, uint16_t src_port);
syn_scan_builder_result_t syn_scan_add_key(syn_scan_options *options, const uint8_t *key, size_t key_len);
syn_scan_builder_result_t syn_scan_add_pps(syn_scan_options *options, uint32_t pps);
syn_scan_builder_result_t syn_scan_add_tick_ms(syn_scan_options *options, uint32_t tick_ms);
syn_scan_builder_result_t syn_scan_add_stat_dashboard(syn_scan_options *options, int enabled);
syn_scan_builder_result_t syn_scan_add_stat_update_interval_ms(syn_scan_options *options, uint32_t interval_ms);
syn_scan_builder_result_t syn_scan_add_tx_batch_pkts(syn_scan_options *options, uint32_t batch_pkts);
syn_scan_builder_result_t syn_scan_add_beol_callback(syn_scan_options *options,
                                                       picker_beol_cb_t callback,
                                                       void *userdata);
syn_scan_builder_result_t syn_scan_add_open_target_callback(syn_scan_options *options,
                                                             syn_scan_open_target_cb_t callback,
                                                             void *userdata);

/* ctx must be zero-initialized and cleared before reuse. */
syn_scan_builder_result_t syn_scan_start(struct SynScanCtx *ctx);

#endif
