#include "rx.h"
#include "stats.h"
#include "../packet/npcap.h"
#include "../packet/pkt.h"
#include <synchapi.h>
#include <windows.h>
#include <winerror.h>
#include <string.h>

static int open_rx(SynScanCtx *ctx, pcap_t **out_hndl)
{
    pcap_t *hndl = open_pcap(&ctx->route, ctx->options.packet.src_port);
    if (!hndl)
    {
        syn_scan_stop(ctx, SYN_SCAN_QUIT_RX_DIED, "RX thread failed to open pcap handle");
        return 1;
    }

    *out_hndl = hndl;
    return 0;
}

static void prepare_events(SynScanCtx *ctx, pcap_t *hndl, HANDLE wait_handles[2])
{
    wait_handles[0] = ctx->rx_stop;
    wait_handles[1] = pcap_getevent(hndl);
}

static pcap_recv_error recv_reply(const syn_scan_options_t *cfg, pcap_t *hndl, scan_target_t *host)
{
    uint32_t addr = 0;
    uint16_t port = 0;
    pcap_recv_error status = pcap_recv(cfg, hndl, &addr, &port);

    if (status == PCAP_RECV_OPEN || status == PCAP_RECV_CLOSED)
    {
        uint32_t net_addr = htonl(addr);
        memcpy(host->ip, &net_addr, 4);
        host->port = port;
    }

    return status;
}

static bool is_retransmitted(SynScanCtx *ctx, scan_target_t *host)
{
    AcquireSRWLockShared(&ctx->lock);
    bool seen = scan_target_hashset_exists(&ctx->seen, host);
    ReleaseSRWLockShared(&ctx->lock);

    return seen;
}

static bool target_seen(SynScanCtx *ctx, scan_target_t *host)
{
    AcquireSRWLockExclusive(&ctx->lock);
    if (scan_target_hashset_exists(&ctx->seen, host))
    {
        ReleaseSRWLockExclusive(&ctx->lock);
        return false;
    }

    bool ok = scan_target_hashset_put(&ctx->seen, host);
    ReleaseSRWLockExclusive(&ctx->lock);

    if (!ok)
    {
        scan_logger_error("failed to record scan response in the seen hashset");
    }

    return ok;
}

static void record_target(SynScanCtx *ctx, scan_target_t *host, pcap_recv_error status)
{
    bool is_open = (status == PCAP_RECV_OPEN);
    bool open_added = false;
    syn_scan_open_target_cb_t open_target_cb = NULL;
    void *ot_cb_userdata = NULL;

    if (is_open) {
        AcquireSRWLockExclusive(&ctx->open_popper_lock);
        scan_target_list_t *open_p = ctx->open_queue ? ctx->open_queue : &ctx->open;
        if (stl_push(&open_p, *host) == 0) {
            open_added = true;
            WakeConditionVariable(&ctx->open_target_found);
        }
        ReleaseSRWLockExclusive(&ctx->open_popper_lock);
    }

    AcquireSRWLockExclusive(&ctx->lock);
    scan_target_list_t *alive_p = &ctx->alive;
    stl_push(&alive_p, *host);
    syn_stat_update_field(&ctx->stats, SYN_SCAN_STAT_ALIVE, SYN_SCAN_STAT_INCREMENT);

    if (is_open)
    {
        open_target_cb = ctx->options.open_target_cb;
        ot_cb_userdata = ctx->options.open_target_userdata;
        syn_stat_update_field(&ctx->stats, SYN_SCAN_STAT_OPEN, SYN_SCAN_STAT_INCREMENT);
    }
    else
    {
        syn_stat_update_field(&ctx->stats, SYN_SCAN_STAT_CLOSED, SYN_SCAN_STAT_INCREMENT);
    }
    ReleaseSRWLockExclusive(&ctx->lock);

    if (open_added && open_target_cb != NULL) {
        uint32_t addr;
        memcpy(&addr, host->ip, sizeof(addr));
        open_target_cb(addr, host->port, ot_cb_userdata);
    }

    char ip_str[INET_ADDRSTRLEN] = {0};
    inet_ntop(AF_INET, host->ip, ip_str, sizeof(ip_str));
    //if(is_open)
    scan_logger_info("the host at %s is alive and the port %u is %s.", ip_str, host->port, is_open ? "open" : "fucking closed!");
}

static void drain_replies(SynScanCtx *ctx, pcap_t *hndl)
{
    scan_target_t host;
    while (WaitForSingleObject(ctx->rx_stop, 0) != WAIT_OBJECT_0)
    {
        pcap_recv_error status = recv_reply(&ctx->options.packet, hndl, &host);
        if (status == PCAP_RECV_TIMEOUT || status == PCAP_RECV_ERR)
        {
            break;
        }
        if (status == PCAP_RECV_IGNORE)
        {
            continue;
        }

        syn_stat_update_field(&ctx->stats, SYN_SCAN_STAT_RX, SYN_SCAN_STAT_INCREMENT);
        if (!is_retransmitted(ctx, &host) && target_seen(ctx, &host))
        {
            record_target(ctx, &host, status);
        }
    }
}


DWORD WINAPI syn_scan_rx(LPVOID arg)
{
    SynScanCtx *ctx = (SynScanCtx *)arg;

    pcap_t *rx_hndl = NULL;
    if (open_rx(ctx, &rx_hndl) == 0)
    {
        HANDLE wait_handles[2];
        prepare_events(ctx, rx_hndl, wait_handles);

        while (WaitForMultipleObjects(2, wait_handles, FALSE, 100) != WAIT_OBJECT_0)
        {
            drain_replies(ctx, rx_hndl);
        }

        pcap_close(rx_hndl);
        return 0;
    }

    return 1;
}
