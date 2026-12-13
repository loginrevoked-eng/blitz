#include "tx.h"
#include "stats.h"
#include "methods.h"
#include "methods_internal.h"
#include "../packet/npcap.h"
#include "../packet/pkt.h"
#include "../packet/syn.h"
#include "../throttler/rate.h"
#include "../picker/picker.h"

#include <minwindef.h>
#include <stdint.h>
#include <string.h>
#include <sysinfoapi.h>
#include <winnt.h>

static int open_tx(SynScanCtx *ctx, pcap_t **out_hndl)
{
    pcap_t *hndl = open_pcap(&ctx->route, ctx->options.packet.src_port);
    if (!hndl)
    {
        syn_scan_stop(ctx, SYN_SCAN_QUIT_TX_DIED, "TX thread failed to open pcap handle");
        return 1;
    }

    *out_hndl = hndl;
    return 0;
}

static bool pick_target(SynScanCtx *ctx, scan_target_t *out)
{
    ipv4_t target_ip = 0;
    uint16_t target_port = 0;

    picker_error_t err = picker_pick(&ctx->picker, &target_ip, &target_port);
    if (err != PICKER_OK)
    {
        syn_scan_quit_reason_t reason = err == PICKER_ERROR_EXHAUSTED
            ? SYN_SCAN_QUIT_TX_FINISHED
            : SYN_SCAN_QUIT_PICKER_ERROR_OCCURED;
        syn_scan_stop(ctx, reason,
            "IP picker error: %s (code=%d)", picker_error_to_string(err), (int)err);
        return false;
    }

    //scan_logger_info("picker draw => %u:%u:%u:%u:%u",
    //    (unsigned)((target_ip >> 24) & 0xFFu),
    //    (unsigned)((target_ip >> 16) & 0xFFu),
    //    (unsigned)((target_ip >> 8) & 0xFFu),
    //    (unsigned)(target_ip & 0xFFu),
    //    (unsigned)target_port);

    memcpy(out->ip, &target_ip, sizeof(target_ip));
    out->port = target_port;
    return true;
}

static int send_probe(SynScanCtx *ctx, pcap_t *hndl, pcap_batch_t *batch, scan_target_t *target)
{
    struct eth_hdr_t pkt;
    syn_init(&pkt, &ctx->options.packet, target, 54346);

    //int is_flush = batch->count >= batch->capacity;
    //scan_logger_info_m(is_flush ? 0 : 1, "%s", is_flush ? "flushing " : "pushing");
    //if (is_flush)
    //    scan_logger_info_m(1, "(batch size = %lu)", batch->count);
    if (pcap_batch_push_or_flush(hndl, batch, &pkt) != PCAP_SEND_OK)
    {
        syn_scan_stop(ctx, SYN_SCAN_QUIT_TX_DIED, "TX thread failed to send packet");
        return 1;
    }

    return 0;
}


static void record_covered_ip(SynScanCtx *ctx, const scan_target_t *target)
{
    scan_target_t address = *target;
    address.port = 0;
    int newly_covered = 0;
    int failed = 0;

    AcquireSRWLockExclusive(&ctx->lock);
    if (!scan_target_hashset_exists(&ctx->covered, &address)) {
        if (scan_target_hashset_put(&ctx->covered, &address))
            newly_covered = 1;
        else
            failed = 1;
    }
    ReleaseSRWLockExclusive(&ctx->lock);

    if (newly_covered)
        syn_stat_update_field(&ctx->stats, SYN_SCAN_STAT_COVERED, SYN_SCAN_STAT_INCREMENT);
    else if (failed)
        scan_logger_error("failed to record covered IP in the coverage hashset");
}



static int tx_loop(SynScanCtx *ctx, pcap_t *hndl)
{
    pcap_batch_t batch = {0};
    if (pcap_batch_init(&batch, ctx->options.tx_batch_pkts) != 0)
    {
        return 1;
    }

    int rc = 0;

    scan_logger_info_m(1, "");

    ULONGLONG last_stat_update = 0;
    while (!syn_scan_tx_pause_point(ctx))
    {
        //scan_logger_info_m(1, "loop restarted...");
        scan_target_t target;
        if (!pick_target(ctx, &target))
        {
            break;
        }

        //scan_logger_info_m(1, "picked a target...");
        scan_target_t picked_target = target;

        //scan_logger_info_m(1, "preparing to send the next pkt/s...");
        if (send_probe(ctx, hndl, &batch, &target) != 0)
        {
            rc = 1;
            break;
        }

        syn_stat_update_field(&ctx->stats, SYN_SCAN_STAT_TX, SYN_SCAN_STAT_INCREMENT);
        uint64_t tx = atomic_load_explicit(&ctx->stats.tx, memory_order_relaxed);
        rate_throttle_wait(&ctx->rate, ctx->tx_stop, tx);
        uint64_t epps = syn_scan_calculate_epps(ctx);

        if (scan_logger_output_is_terminal() && ctx->options.stat_dashboard)
        {
            ULONGLONG now = GetTickCount64();
            if (now - last_stat_update >= ctx->options.stat_update_interval_ms)
            {
                char stats[1024 * 8];
                syn_scan_format_stats(ctx, stats, sizeof(stats));
                scan_logger_info_m(0, "\r\x1b[2K%llu epps %s", (unsigned long long)epps, stats);
                last_stat_update = now;
            }
        }
        else if (scan_logger_output_is_terminal())
        {
            scan_logger_info_m(0, "\r\x1b[2K%llu epps", (unsigned long long)epps);
        }



        //scan_logger_info_m(1, "updating pkts stat...");
        syn_stat_update_field(&ctx->stats, SYN_SCAN_STAT_PKTS, SYN_SCAN_STAT_INCREMENT);
        //scan_logger_info_m(1, "recording the covered ip stat...");
        record_covered_ip(ctx, &picked_target);
        //scan_logger_info_m(1, "recorded the coverd ip stat");
    }

    //scan_logger_info_m(1, "tx stop has been set...");

    if (pcap_batch_flush(hndl, &batch) != PCAP_SEND_OK)
    {
        rc = 1;
    }

    pcap_batch_free(&batch);
    //scan_logger_info_m(1, "tx is returning %d", rc);
    return rc;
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
