#include "rx.h"
#include "stats.h"

DWORD WINAPI syn_scan_rx(LPVOID arg)
{
    SynScanCtx *ctx = (SynScanCtx *)arg;

    char err[PCAP_ERRBUF_SIZE];
    pcap_t *rx_hndl = open_handle(&ctx->route, err, PCAP_ERRBUF_SIZE);
    if (!rx_hndl)
    {
        syn_scan_trigger_quit(ctx, SYN_SCAN_QUIT_RX_DIED, "RX thread failed to open pcap handle, %s", err);
        return 1;
    }

    set_filters(rx_hndl, ctx->cfg.src_port);

    HANDLE pkt_event = pcap_getevent(rx_hndl);
    HANDLE wait_handles[2] = { ctx->rx_stop, pkt_event };

    for(;;)
    {
        DWORD w = WaitForMultipleObjects(2, wait_handles, FALSE, 100);
        if (w == WAIT_OBJECT_0)
        {
            break;
        }

        scan_target_t host;
        int status;//-2=pcap error, -1=our error, 1=not ours, 0=alive
        int is_open = 0;
        while (1)
        {
            is_open = 0;
            status = recv_pcap_pkt(&ctx->cfg, rx_hndl, &host, &is_open);
            if (status == -2)
                break;
            if(status == -3)
            {
                error("pcap failed to read..");
                break;
            }
            if(status == -1)
            {
                error("timeout while reading from pcap...");
                break;
            }
            if (status != 0)
                continue;
            syn_stat_update_field(&ctx->stats, SYN_SCAN_STAT_RX, SYN_SCAN_STAT_INCREMENT);
            uint64_t key = scan_target_u64_cannonical_key(&host);
            AcquireSRWLockExclusive(&ctx->lock);
            if (SynScannerHashSet_GetU64(ctx->seen, key))
            {
                ReleaseSRWLockExclusive(&ctx->lock);
                continue;
            }

            if (!SynScannerHashSet_PutU64(ctx->seen, key))
            {
                ReleaseSRWLockExclusive(&ctx->lock);
                error("failed to record scan response in the seen hashset");
                continue;
            }

            scan_target_list_t *alive_p = &ctx->alive;
            list_push(&alive_p, host);
            syn_stat_update_field(&ctx->stats, SYN_SCAN_STAT_ALIVE, SYN_SCAN_STAT_INCREMENT);
            if (is_open)
            {
                scan_target_list_t *open_p = &ctx->open;
                list_push(&open_p, host);
                syn_stat_update_field(&ctx->stats, SYN_SCAN_STAT_OPEN, SYN_SCAN_STAT_INCREMENT);
            }
            ReleaseSRWLockExclusive(&ctx->lock);

            char ip_str[INET_ADDRSTRLEN] = {0};
            inet_ntop(AF_INET, host.ip, ip_str, sizeof(ip_str));
            info("the host at %s is alive and the port %u is %s.", ip_str,host.port, is_open ? "open" : "fucking closed!");
        }
    }

    pcap_close(rx_hndl);
    return 0;
}
