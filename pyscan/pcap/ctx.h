#ifndef CTX_H
#define CTX_H

#include "dbg.h"
#include "stats.h"
#include <stddef.h>
#include <synchapi.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdint.h>

#include "logging.h"
#include "pcap/pcap.h"
#include "pcap_i.h"
#include "picker/cidr.h"
#include "picker/init.h"
#include "picker/picker.h"
#include "pkt.h"
#include "route.h"
#include "scan.h"
#include "picker/init.h"

#include <stddef.h>
#include <stdint.h>
#include "list.h"
#include "str.h"
#include "rate.h"


#include "hashset/hashset.h"

typedef enum{
    SYN_SCAN_QUIT_RX_DIED,
    SYN_SCAN_QUIT_TX_DIED,
    SYN_SCAN_QUIT_CTRL_C,
    SYN_SCAN_QUIT_POOL_EXHAUSED,
    SYN_SCAN_QUIT_FINISHED,
}SynScanQuitReason;

typedef struct{
    HANDLE event;
    SynScanQuitReason reason;
    char *msg;
}QuitEventWrapper;


typedef struct{
    uint32_t pps;
}syn_scan_settings_t;

typedef struct SynScanCtx {
    scan_target_list_t     open;
    scan_target_list_t     alive;
    SRWLOCK                lock;
    HANDLE                 tx_stop;
    QuitEventWrapper       quit;
    HANDLE                 rx_stop;
    u16_list_t             ports;
    SynScannerHashSet      *seen;
    IpPicker               *picker;
    HANDLE                 rxth;
    HANDLE                 txth;
    struct route_t         route;
    syn_scan_config_t      cfg;
    syn_scan_settings_t    settings;
    rate_throttle_t        rate;
    SynScanStats           stats;
} SynScanCtx;


void syn_scan_trigger_quit(SynScanCtx *ctx, SynScanQuitReason reason, const char *fmt, ...);
void syn_scan_ctx_clear(SynScanCtx *ctx);
int syn_scan_init_ctx(SynScanCtx *ctx, IpPicker *picker, struct route_t *route, const syn_scan_config_t *cfg, u16_list_t ports, uint32_t pps, uint32_t tick_ms);

#endif /* CTX_H */
