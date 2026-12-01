#ifndef SCANNER_H
#define SCANNER_H

#include "ctx.h"
#include "list.h"
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SYN_SCAN_WAIT_QUIT,
    SYN_SCAN_WAIT_TX,
    SYN_SCAN_WAIT_RX,
    SYN_SCAN_WAIT_ALL
} SynScanWaitableComponent;

struct string_view {
    char *str;
    uint32_t len;
};

struct picker_settings {
    char *cidr;
    uint32_t bucket_width;
    uint32_t cooldown;
    IpPickerFlags flags;
    u16_list_t *ports;
};

struct syn_scan_options_t {
    struct picker_settings *ps;
    struct string_view key;
    uint16_t src_port;
    u16_list_t ports;
    uint32_t pps;
    uint32_t tick_ms;
};

struct picker_settings picker_settings_init(char *cidr, uint32_t bucket_width, uint32_t cooldown, IpPickerFlags flags, u16_list_t *ports);
struct syn_scan_options_t syn_scan_options_init(struct picker_settings *ps, char *key_str, uint32_t key_len, uint16_t src_port, u16_list_t ports, uint32_t pps, uint32_t tick_ms);

bool syn_scan_inittialize(SynScanCtx *ctx, struct syn_scan_options_t *opt);
int syn_scan_wait(SynScanCtx *ctx, SynScanWaitableComponent component, DWORD timeout_ms, DWORD drain_ms);

uint32_t syn_scan_render_open_ports_buf(SynScanCtx *ctx, char *out, uint32_t cap);
char *syn_scan_render_open_ports(SynScanCtx *ctx);
int send_pkt(pcap_t *hndl, const syn_scan_options_t *cfg, uint32_t ip, uint16_t port);
#endif // SCANNER_H
