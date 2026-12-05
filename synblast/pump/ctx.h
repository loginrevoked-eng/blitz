#ifndef CTX_H
#define CTX_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <synchapi.h>

#include "pcap/pcap.h"
#include "dbg.h"
#include "builder.h"
#include "list.h"
#include "stats.h"
#include "str.h"

#include "../scanlogger/scanlogger.h"
#include "../arp/map.h"
#include "../packet/npcap.h"
#include "../packet/pkt.h"
#include "../route/route.h"
#include "../throttler/rate.h"

#include "../set/set.h"
#include "../picker/addr/cidr.h"
#include "../picker/picker.h"

typedef enum {
    SYN_SCAN_QUIT_RX_DIED,
    SYN_SCAN_QUIT_TX_DIED,
    SYN_SCAN_QUIT_CTRL_C,
    SYN_SCAN_QUIT_PICKER_ERROR_OCCURED,
    SYN_SCAN_QUIT_TX_FINISHED,
    SYN_SCAN_QUIT_REQUESTED,
} syn_scan_quit_reason_t;

typedef enum {
    SYN_SCAN_WAIT_QUIT,
    SYN_SCAN_WAIT_TX,
    SYN_SCAN_WAIT_RX,
    SYN_SCAN_WAIT_ALL
} SynScanWaitableComponent;

typedef struct {
    HANDLE                 event;
    syn_scan_quit_reason_t reason;
    char                  *msg;
} quit_event_t;

typedef struct {
    uint32_t pps;
    uint32_t tick_ms;
    int stat_dashboard;
    uint32_t stat_update_interval_ms;
    uint32_t tx_batch_pkts;
    syn_scan_open_target_cb_t open_target_cb;
    void *ot_cb_userdata;
} syn_scan_settings_t;

struct picker_settings {
    char         *cidr;
    uint32_t      bucket_width;
    uint32_t      cooldown;
    picker_flags_t flags;
    portlist_t   *ports;
    picker_beol_cb_t beol_cb;
    void *beol_userdata;
};

struct SynScanCtx {
    scan_target_list_t    open;
    scan_target_list_t    alive;
    syn_scan_options      options;
    struct arp_cache_t    arp_cache;
    SRWLOCK               lock;
    SRWLOCK               open_popper_lock;
    CONDITION_VARIABLE    open_target_found;
    scan_target_list_t   *open_queue;
    HANDLE                tx_stop;
    HANDLE                tx_paused;
    SRWLOCK               tx_pause_lock;
    SRWLOCK               picker_stop_lock;
    CONDITION_VARIABLE    tx_pause_changed;
    int                   tx_is_paused;
    quit_event_t          quit;
    HANDLE                rx_stop;
    portlist_t            ports;
    scan_target_hashset_t seen;
    scan_target_hashset_t covered;
    picker_t               picker;
    HANDLE                rxth;
    HANDLE                txth;
    struct route_t        route;
    int                   route_is_custom;
    rate_throttle_t       rate;
    SynScanStats          stats;
    volatile LONG         wait_active;
    volatile LONG         clearing;
};
typedef struct SynScanCtx syn_scan_ctx_t;

void syn_scan_stop(syn_scan_ctx_t *ctx, syn_scan_quit_reason_t reason,
                   const char *fmt, ...);
void syn_scan_ctx_clear(syn_scan_ctx_t *ctx);
int syn_scan_ctx_add_port(syn_scan_ctx_t *ctx, uint16_t port);
bool syn_scan_consume_target(syn_scan_ctx_t *ctx, scan_target_t *out);
int syn_scan_init_ctx(syn_scan_ctx_t *ctx, const struct picker_settings *picker_cfg, const syn_scan_options_t *cfg, const syn_scan_settings_t *settings);
int syn_scan_wait(syn_scan_ctx_t *ctx, SynScanWaitableComponent component, DWORD quit_timeout, DWORD tx_timeout, DWORD rx_timeout, DWORD replies_wait_ms);
HANDLE syn_scan_wait_async(syn_scan_ctx_t *ctx, SynScanWaitableComponent component, DWORD quit_timeout, DWORD tx_timeout, DWORD rx_timeout, DWORD replies_wait_ms);
int syn_scan_format_config(const syn_scan_ctx_t *ctx, char *out, uint32_t cap);
const char *syn_ctx_quit_reason_to_string(syn_scan_quit_reason_t reason);
void picker_settings_init(struct picker_settings *settings, char *cidr,
                          uint32_t bucket_width, uint32_t cooldown_ms,
                          picker_flags_t flags, portlist_t *ports,
                          picker_beol_cb_t beol_cb, void *beol_userdata);
void syn_scan_settings_init(syn_scan_settings_t *settings, uint32_t pps,
                            uint32_t tick_ms);
uint32_t render_open_ports_buf(syn_scan_ctx_t *ctx, char *out, uint32_t cap);
char *scanner_ext_render_open_ports(syn_scan_ctx_t *ctx);
int syn_scan_init_ctx_flat(
    syn_scan_ctx_t *ctx,
    const char *cidr,
    const char *ports,
    const uint32_t cooldown_ms,
    picker_flags_t flags,
    uint16_t src_port,
    const uint8_t *key,
    size_t key_len,
    uint32_t pps,
    uint32_t tick_ms,
    int stat_dashboard,
    uint32_t stat_update_interval_ms,
    uint32_t tx_batch_pkts,
    picker_beol_cb_t beol_cb,
    void *beol_userdata,
    syn_scan_open_target_cb_t open_target_cb,
    void *ot_cb_userdata);
#endif /* CTX_H */
