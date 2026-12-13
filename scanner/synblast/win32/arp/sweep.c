#include "sweep.h"

#include "packet.h"
#include "../scanlogger/scanlogger.h"
#include "../route/route.h"

#include <pcap/pcap.h>
#include <limits.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <windows.h>

typedef struct {
    pcap_t *tx_capture;
    pcap_t *rx_capture;
    const struct route_t *route;
    const cidr_range_t *overlap;
    struct arp_cache_t *cache;
    HANDLE tx_done;
    HANDLE stop_tx;
    volatile LONG tx_failed;
    volatile LONG rx_failed;
} arp_sweep_state_t;

static uint32_t ipv4_from_bytes(const uint8_t ip[4])
{
    return ((uint32_t)ip[0] << 24) |
           ((uint32_t)ip[1] << 16) |
           ((uint32_t)ip[2] << 8) |
           (uint32_t)ip[3];
}

static int cidr_range_to_text(const cidr_range_t *range, char *out, uint32_t cap)
{
    if (range == NULL || out == NULL || cap == 0 ||
        range->start > range->end || range->prefix > 32)
        return 0;

    uint32_t mask = range->prefix == 0 ? 0 : UINT32_MAX << (32 - range->prefix);
    if ((range->start & mask) != range->start ||
        range->end != (range->start | ~mask))
        return 0;

    char ip[16];
    if (!ipv4_repr(range->start, ip, sizeof(ip)))
        return 0;

    int written = snprintf(out, cap, "%s/%u", ip, (unsigned)range->prefix);
    if (written < 0 || (uint32_t)written >= cap) {
        out[0] = '\0';
        return 0;
    }
    return 1;
}

static int send_requests(arp_sweep_state_t *state)
{
    uint8_t source_ip[4];
    memcpy(source_ip, &state->route->if_addr.ipv4, sizeof(source_ip));
    uint32_t source_addr = ipv4_from_bytes(source_ip);

    for (uint64_t value = state->overlap->start; value <= state->overlap->end; ++value) {
        if (WaitForSingleObject(state->stop_tx, 0) == WAIT_OBJECT_0)
            return 1;
        if ((uint32_t)value == source_addr)
            continue;

        uint32_t addr = (uint32_t)value;
        uint8_t target_ip[4] = {
            (uint8_t)(addr >> 24), (uint8_t)(addr >> 16),
            (uint8_t)(addr >> 8), (uint8_t)addr
        };
        struct arp_packet_t request;
        if (arp_build_request(&request, (uint8_t *)state->route->if_addr.mac,
                              source_ip, target_ip) != 0)
            return 1;

        uint8_t frame[60] = {0};
        memcpy(frame, &request, sizeof(request));
        if (pcap_sendpacket(state->tx_capture, frame, sizeof(frame)) != 0) {
            scan_logger_error("ARP request send failed: %s", pcap_geterr(state->tx_capture));
            return 1;
        }
    }

    return 0;
}

static DWORD WINAPI arp_tx_worker(LPVOID arg)
{
    arp_sweep_state_t *state = (arp_sweep_state_t *)arg;
    if (send_requests(state) != 0)
        InterlockedExchange(&state->tx_failed, 1);
    SetEvent(state->tx_done);
    return 0;
}

static DWORD WINAPI arp_rx_worker(LPVOID arg)
{
    arp_sweep_state_t *state = (arp_sweep_state_t *)arg;
    uint8_t source_ip[4];
    memcpy(source_ip, &state->route->if_addr.ipv4, sizeof(source_ip));

    for (;;) {
        struct pcap_pkthdr *header = NULL;
        const u_char *bytes = NULL;
        int result = pcap_next_ex(state->rx_capture, &header, &bytes);
        if (result == 0) {
            if (WaitForSingleObject(state->tx_done, 0) == WAIT_OBJECT_0)
                return 0;
            continue;
        }
        if (result < 0) {
            scan_logger_error("ARP reply capture failed: %s", pcap_geterr(state->rx_capture));
            InterlockedExchange(&state->rx_failed, 1);
            SetEvent(state->stop_tx);
            SetEvent(state->tx_done);
            return 1;
        }

        struct arp_packet_t reply;
        if (arp_from_wire(&reply, bytes, header->caplen, ARP_OP_REPLY) != 0 ||
            memcmp(reply.arp.tpa, source_ip, sizeof(source_ip)) != 0)
            continue;

        uint32_t sender_ip = ipv4_from_bytes(reply.arp.spa);
        if (sender_ip < state->overlap->start || sender_ip > state->overlap->end)
            continue;

        struct arp_cache_entry_t entry = {0};
        memcpy(entry.mac, reply.arp.sha, sizeof(entry.mac));
        if (arp_cache_set(state->cache, sender_ip, entry) != 0) {
            scan_logger_error("Failed to store ARP reply in cache");
            InterlockedExchange(&state->rx_failed, 1);
            SetEvent(state->stop_tx);
            SetEvent(state->tx_done);
            return 1;
        }
    }
}

static int set_arp_filter(pcap_t *capture)
{
    struct bpf_program filter = {0};
    if (pcap_compile(capture, &filter, "arp", 1, PCAP_NETMASK_UNKNOWN) != 0) {
        scan_logger_error("ARP sweep filter compile failed: %s", pcap_geterr(capture));
        return 1;
    }
    if (pcap_setfilter(capture, &filter) != 0) {
        scan_logger_error("ARP sweep filter setup failed: %s", pcap_geterr(capture));
        pcap_freecode(&filter);
        return 1;
    }
    pcap_freecode(&filter);
    return 0;
}

int arp_sweep(const cidr_range_t *target, const cidr_range_t *this_device,
              struct arp_cache_t *ac, uint32_t rx_timeout_ms)
{
    if (target == NULL || this_device == NULL || ac == NULL ||
        rx_timeout_ms == 0 || rx_timeout_ms > INT_MAX)
        return 1;

    cidr_range_t overlap;
    if (cidr_overlapped(target, this_device, &overlap) == 1)
    {
        scan_logger_debug("skipping arp sweep because target range didnt overlap with this device's subnet...");
        return 0;
    }

    scan_logger_debug("starting arp sweep since target range overlaps with this device's subnet...");
    struct route_t route;
    if (!route_load(&route)) {
        scan_logger_error("ARP sweep could not load the active route");
        return 1;
    }

    char errbuf[PCAP_ERRBUF_SIZE] = {0};
    pcap_t *tx_capture = pcap_open_live(route.if_name, 65535, 1, 100, errbuf);
    if (tx_capture == NULL) {
        scan_logger_error("ARP sweep could not open %s: %s", route.if_name, errbuf);
        return 1;
    }
    pcap_t *rx_capture = pcap_open_live(route.if_name, 65535, 1,
                                        (int)rx_timeout_ms, errbuf);
    if (rx_capture == NULL) {
        scan_logger_error("ARP sweep could not open receive handle on %s: %s", route.if_name, errbuf);
        pcap_close(tx_capture);
        return 1;
    }

    if (pcap_datalink(tx_capture) != DLT_EN10MB ||
        pcap_datalink(rx_capture) != DLT_EN10MB) {
        scan_logger_error("ARP sweep requires an Ethernet capture interface");
        pcap_close(rx_capture);
        pcap_close(tx_capture);
        return 1;
    }
    if (set_arp_filter(rx_capture) != 0) {
        pcap_close(rx_capture);
        pcap_close(tx_capture);
        return 1;
    }

    arp_sweep_state_t state = {
        .tx_capture = tx_capture,
        .rx_capture = rx_capture,
        .route = &route,
        .overlap = &overlap,
        .cache = ac
    };
    state.tx_done = CreateEvent(NULL, TRUE, FALSE, NULL);
    state.stop_tx = CreateEvent(NULL, TRUE, FALSE, NULL);
    if (state.tx_done == NULL || state.stop_tx == NULL) {
        scan_logger_error("ARP sweep could not create worker events");
        if (state.tx_done != NULL)
            CloseHandle(state.tx_done);
        if (state.stop_tx != NULL)
            CloseHandle(state.stop_tx);
        pcap_close(rx_capture);
        pcap_close(tx_capture);
        return 1;
    }

    HANDLE rx_thread = CreateThread(NULL, 0, arp_rx_worker, &state, 0, NULL);
    if (rx_thread == NULL) {
        scan_logger_error("ARP sweep could not start receive worker");
        CloseHandle(state.stop_tx);
        CloseHandle(state.tx_done);
        pcap_close(rx_capture);
        pcap_close(tx_capture);
        return 1;
    }

    HANDLE tx_thread = CreateThread(NULL, 0, arp_tx_worker, &state, 0, NULL);
    if (tx_thread == NULL) {
        scan_logger_error("ARP sweep could not start transmit worker");
        SetEvent(state.stop_tx);
        SetEvent(state.tx_done);
        WaitForSingleObject(rx_thread, INFINITE);
        CloseHandle(rx_thread);
        CloseHandle(state.stop_tx);
        CloseHandle(state.tx_done);
        pcap_close(rx_capture);
        pcap_close(tx_capture);
        return 1;
    }

    WaitForSingleObject(tx_thread, INFINITE);
    WaitForSingleObject(rx_thread, INFINITE);

    int result = (state.tx_failed == 0 && state.rx_failed == 0) ? 0 : 1;
    char overlap_cidr_text[20];
    if (cidr_range_to_text(&overlap, overlap_cidr_text, sizeof(overlap_cidr_text)))
        scan_logger_debug("arp sweep finished for %s.", overlap_cidr_text);
    CloseHandle(tx_thread);
    CloseHandle(rx_thread);
    CloseHandle(state.stop_tx);
    CloseHandle(state.tx_done);
    pcap_close(rx_capture);
    pcap_close(tx_capture);
    return result;
}
