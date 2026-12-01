#include "tx.h"
#include "stats.h"
#include "../packet/npcap.h"
#include "../packet/pkt.h"
#include "../packet/syn.h"
#include "../throtller/rate.h"
#include "../../picker/picker.h"

#include <minwindef.h>
#include <stdint.h>
#include <string.h>

static int open_tx(SynScanCtx *ctx, pcap_t **out_hndl)
{
    pcap_t *hndl = open_pcap(&ctx->route, ctx->cfg.src_port);
    if (!hndl)
    {
        syn_scan_trigger_quit(ctx, SYN_SCAN_QUIT_TX_DIED, "TX thread failed to open pcap handle");
        return 1;
    }

    *out_hndl = hndl;
    return 0;
}

static bool pick_target(SynScanCtx *ctx, scan_target_t *out)
{
    Ipv4 target_ip = 0;
    uint16_t target_port = 0;

    int err = IpPicker_PickPair(ctx->picker, &target_ip, &target_port, NULL);
    breakpoint(SYM(target_ip), SYM(err));
    if (!err)
    {
        syn_scan_trigger_quit(ctx, SYN_SCAN_QUIT_POOL_EXHAUSED, "IP pool exhausted or failed to pick somehow... err=%d", err);
        return false;
    }

    memcpy(out->ip, &target_ip, 4);
    out->port = target_port;
    return true;
}

static int send_probe(SynScanCtx *ctx, pcap_t *hndl, scan_target_t *target)
{
    struct eth_hdr_t pkt;
    syn_init(&pkt, &ctx->cfg, target, 54346);

    if (pcap_send(hndl, &pkt) != PCAP_SEND_OK)
    {
        syn_scan_trigger_quit(ctx, SYN_SCAN_QUIT_TX_DIED, "TX thread failed to send packet");
        return 1;
    }

    return 0;
}

static int tx_loop(SynScanCtx *ctx, pcap_t *hndl)
{
    int total_pkts = 0;

    while (WaitForSingleObject(ctx->tx_stop, 0) != WAIT_OBJECT_0)
    {
        scan_target_t target;
        if (!pick_target(ctx, &target))
        {
            break;
        }

        if (WaitForSingleObject(ctx->tx_stop, 0) == WAIT_OBJECT_0)
        {
            break;
        }

        if (send_probe(ctx, hndl, &target) != 0)
        {
            return 1;
        }

        total_pkts++;
        rate_throttle_wait(&ctx->rate);
        syn_stat_update_field(&ctx->stats, SYN_SCAN_STAT_PKTS, SYN_SCAN_STAT_INCREMENT);
    }

    syn_scan_trigger_quit(ctx, SYN_SCAN_QUIT_FINISHED, "%d SYNs sent..", total_pkts);
    return 0;
}

DWORD WINAPI syn_scan_tx(LPVOID arg)
{
    SynScanCtx *ctx = (SynScanCtx *)arg;

    pcap_t *tx_hndl = NULL;
    if (open_tx(ctx, &tx_hndl) == 0)
    {
        int rc = tx_loop(ctx, tx_hndl);
        pcap_close(tx_hndl);
        return (DWORD)rc;
    }

    return 1;
}
