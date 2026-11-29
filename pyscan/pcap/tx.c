#include "tx.h"
#include "arpcache.h"
#include "stats.h"
#include <minwindef.h>
#include <stdint.h>
#include "pkt.h"







DWORD WINAPI syn_scan_tx(LPVOID arg)
{
    SynScanCtx *ctx = (SynScanCtx *)arg;

    struct arp_cache_t *arp_cache = arp_cache_new(128);

    char err[PCAP_ERRBUF_SIZE];
    pcap_t *tx_hndl = open_handle(&ctx->route, err, PCAP_ERRBUF_SIZE);
    int total_pkts = 0;
    if (!tx_hndl)
    {
        syn_scan_trigger_quit(ctx, SYN_SCAN_QUIT_TX_DIED, "TX thread failed to open pcap handle, %s", err);
        return 1;
    }

    while (WaitForSingleObject(ctx->tx_stop, 0) != WAIT_OBJECT_0)
    {

        Ipv4 target_ip = 0;
        uint16_t target_port = 0;

        int err = IpPicker_PickPair(ctx->picker, &target_ip, &target_port, NULL);
        breakpoint(SYM(target_ip), SYM(err));
        if(!err)
        {
            syn_scan_trigger_quit(ctx, SYN_SCAN_QUIT_POOL_EXHAUSED, "IP pool exhausted or failed to pick somehow... err=%d", err);
            break;
        }

        if (WaitForSingleObject(ctx->tx_stop, 0) == WAIT_OBJECT_0)
        {
            break;
        }

        struct arp_cache_entry_t *cached = arp_cache_get(arp_cache, target_ip);
        if (cached != NULL && !cached->accessible)
            continue;

        struct arp_cache_entry_t ac = {0};
        struct arp_cache_entry_t *ac_p = cached ? cached : &ac;

        if (send_pkt(tx_hndl, &ctx->cfg, target_ip, target_port, ac_p) != 0)
        {
            syn_scan_trigger_quit(ctx, SYN_SCAN_QUIT_TX_DIED, "TX thread failed to send packet");
            pcap_close(tx_hndl);
            return 1;
        }

        if (cached == NULL && ac.same_lan)
            arp_cache_set(arp_cache, target_ip, ac);

        rate_throttle_wait(&ctx->rate);
        syn_stat_update_field(&ctx->stats, SYN_SCAN_STAT_PKTS, SYN_SCAN_STAT_INCREMENT);
    }
    syn_scan_trigger_quit(ctx, SYN_SCAN_QUIT_FINISHED, "%d SYNs sent..", total_pkts);
    pcap_close(tx_hndl);
    return 0;
}
