#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../hashset/hashset.h"
#include "../arpcache.h"
#include "../list.h"
#include "../logging.h"
#include "../pcap_i.h"
#include "../picker/picker.h"
#include "../route.h"
#include "../scan.h"

typedef enum {
    QUIT_RX_ERROR,
    QUIT_TX_ERROR,
    QUIT_STOPPED,
    QUIT_POOL_EXHAUSTED,
    QUIT_FINISHED
} QuitReason;

typedef struct {
    SRWLOCK lock;
    HANDLE rx_stop;
    HANDLE tx_stop;
    HANDLE quit_event;
    HANDLE rx_thread;
    HANDLE tx_thread;
    scan_target_list_t open;
    scan_target_list_t alive;
    SynScannerHashSet *seen;
    picker_t picker;
    char *cidr;
    struct route_t route;
    syn_scan_config_t cfg;
    u16_list_t ports;
    uint8_t *key;
    uint32_t pps;
    int total_packets;
    int joined;
    QuitReason reason;
} Scanner;

static void scanner_quit(Scanner *s, QuitReason reason)
{
    AcquireSRWLockExclusive(&s->lock);
    if (WaitForSingleObject(s->quit_event, 0) != WAIT_OBJECT_0) {
        s->reason = reason;
        SetEvent(s->quit_event);
    }
    ReleaseSRWLockExclusive(&s->lock);
}

static DWORD WINAPI receive_worker(LPVOID arg)
{
    Scanner *s = arg;
    char err[PCAP_ERRBUF_SIZE];
    pcap_t *handle = open_handle(&s->route, err, sizeof(err));
    if (!handle) {
        scanner_quit(s, QUIT_RX_ERROR);
        return 1;
    }
    set_filters(handle, s->cfg.src_port);
    HANDLE packet_event = pcap_getevent(handle);
    HANDLE waits[2] = { s->rx_stop, packet_event };

    while (WaitForSingleObject(s->rx_stop, 0) != WAIT_OBJECT_0) {
        if (packet_event)
            WaitForMultipleObjects(2, waits, FALSE, 100);
        else
            WaitForSingleObject(s->rx_stop, 100);

        for (;;) {
            scan_target_t host;
            int is_open = 0;
            int status = recv_pcap_pkt(&s->cfg, handle, &host, &is_open);
            if (status == -2) break;
            if (status == -3) {
                scanner_quit(s, QUIT_RX_ERROR);
                pcap_close(handle);
                return 1;
            }
            if (status != 0) continue;

            uint64_t key = scan_target_u64_cannonical_key(&host);
            AcquireSRWLockExclusive(&s->lock);
            if (SynScannerHashSet_GetU64(s->seen, key)) {
                ReleaseSRWLockExclusive(&s->lock);
                continue;
            }
            if (!SynScannerHashSet_PutU64(s->seen, key)) {
                ReleaseSRWLockExclusive(&s->lock);
                continue;
            }
            scan_target_list_t *alive = &s->alive;
            list_push(&alive, host);
            if (is_open) {
                scan_target_list_t *open = &s->open;
                list_push(&open, host);
            }
            ReleaseSRWLockExclusive(&s->lock);
        }
    }
    pcap_close(handle);
    return 0;
}

static DWORD WINAPI transmit_worker(LPVOID arg)
{
    Scanner *s = arg;
    char err[PCAP_ERRBUF_SIZE];
    pcap_t *handle = open_handle(&s->route, err, sizeof(err));
    if (!handle) {
        scanner_quit(s, QUIT_TX_ERROR);
        return 1;
    }

    uint64_t start_ms = GetTickCount64();
    uint64_t sent = 0;
    while (WaitForSingleObject(s->tx_stop, 0) != WAIT_OBJECT_0) {
        ipv4_t ip = 0;
        uint16_t port = 0;
        if (picker_pick(&s->picker, &ip, &port) != PICKER_OK) {
            scanner_quit(s, QUIT_POOL_EXHAUSTED);
            break;
        }
        if (WaitForSingleObject(s->tx_stop, 0) == WAIT_OBJECT_0) break;
        struct arp_cache_entry_t arp_entry = {0};
        if (send_pkt(handle, &s->cfg, ip, port, &arp_entry) != 0) {
            scanner_quit(s, QUIT_TX_ERROR);
            pcap_close(handle);
            return 1;
        }
        ++sent;
        AcquireSRWLockExclusive(&s->lock);
        s->total_packets = (int)sent;
        ReleaseSRWLockExclusive(&s->lock);
        uint64_t due = start_ms + (sent * 1000ULL) / s->pps;
        uint64_t now = GetTickCount64();
        if (due > now) Sleep((DWORD)(due - now));
    }
    pcap_close(handle);
    if (WaitForSingleObject(s->quit_event, 0) != WAIT_OBJECT_0)
        scanner_quit(s, QUIT_FINISHED);
    return 0;
}

static void scanner_join(Scanner *s, int drain)
{
    if (!s || s->joined) return;
    SetEvent(s->tx_stop);
    if (s->tx_thread) WaitForSingleObject(s->tx_thread, INFINITE);
    if (drain && (s->reason == QUIT_POOL_EXHAUSTED || s->reason == QUIT_FINISHED))
        Sleep(1500);
    SetEvent(s->rx_stop);
    if (s->rx_thread) WaitForSingleObject(s->rx_thread, INFINITE);
    s->joined = 1;
}

__declspec(dllexport) Scanner *syn_scanner_start(
    const char *cidr, const uint16_t *ports, uint32_t port_count,
    uint16_t source_port, const uint8_t *key, size_t key_len,
    uint32_t pps, uint32_t bucket_width, uint32_t cooldown_ms,
    int exclude_private)
{
    if (!cidr || !*cidr || !ports || !port_count || !source_port ||
        !key || !key_len || !pps || !bucket_width) return NULL;

    Scanner *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    InitializeSRWLock(&s->lock);
    s->key = malloc(key_len);
    if (!s->key) goto fail;
    memcpy(s->key, key, key_len);
    if (!route_init(&s->route)) goto fail;

    s->cidr = _strdup(cidr);
    if (!s->cidr) goto fail;
    if (u16_list_inits(&s->ports, port_count) != 0) goto fail;
    u16_list_t *ports_ptr = &s->ports;
    for (uint32_t i = 0; i < port_count; ++i) {
        if (!ports[i] || u16_list_push(&ports_ptr, ports[i]) != 0) goto fail;
    }
    if (picker_set_cidr(&s->picker, s->cidr) != PICKER_OK ||
        picker_set_bucket_width(&s->picker, bucket_width) != PICKER_OK ||
        picker_set_cooldown(&s->picker, cooldown_ms) != PICKER_OK ||
        picker_set_ports(&s->picker, s->ports.items, s->ports.len) != PICKER_OK ||
        picker_set_flags(&s->picker, exclude_private ? PICKER_EXCLUDE_PRIVATE_RANGES : PICKER_FLAG_NONE) != PICKER_OK ||
        picker_init(&s->picker) != PICKER_OK) goto fail;
    if (list_inits(&s->open, 64) != 0 || list_inits(&s->alive, 64) != 0) goto fail;
    s->seen = SynScannerHashSet_New(65535);
    s->rx_stop = CreateEvent(NULL, TRUE, FALSE, NULL);
    s->tx_stop = CreateEvent(NULL, TRUE, FALSE, NULL);
    s->quit_event = CreateEvent(NULL, TRUE, FALSE, NULL);
    if (!s->seen || !s->rx_stop || !s->tx_stop || !s->quit_event) goto fail;

    syn_cfg_init(&s->cfg, &s->route, source_port, s->key, key_len);
    s->pps = pps;
    s->rx_thread = CreateThread(NULL, 0, receive_worker, s, 0, NULL);
    if (!s->rx_thread) goto fail;
    s->tx_thread = CreateThread(NULL, 0, transmit_worker, s, 0, NULL);
    if (!s->tx_thread) {
        SetEvent(s->rx_stop);
        WaitForSingleObject(s->rx_thread, INFINITE);
        goto fail;
    }
    return s;

fail:
    if (s->rx_thread) CloseHandle(s->rx_thread);
    if (s->tx_thread) CloseHandle(s->tx_thread);
    if (s->rx_stop) CloseHandle(s->rx_stop);
    if (s->tx_stop) CloseHandle(s->tx_stop);
    if (s->quit_event) CloseHandle(s->quit_event);
    list_frees(&s->open);
    list_frees(&s->alive);
    u16_list_frees(&s->ports);
    SynScannerHashSet_Free(s->seen);
    picker_clear(&s->picker);
    free(s->cidr);
    free(s->key);
    free(s);
    return NULL;
}

__declspec(dllexport) void syn_scanner_wait(Scanner *s)
{
    if (!s || s->joined) return;
    WaitForSingleObject(s->quit_event, INFINITE);
    scanner_join(s, 1);
}

__declspec(dllexport) void syn_scanner_stop(Scanner *s)
{
    if (!s || s->joined) return;
    scanner_quit(s, QUIT_STOPPED);
    scanner_join(s, 0);
}

__declspec(dllexport) uint32_t syn_scanner_result_count(Scanner *s, int open_only)
{
    if (!s) return 0;
    AcquireSRWLockShared(&s->lock);
    uint32_t count = open_only ? s->open.len : s->alive.len;
    ReleaseSRWLockShared(&s->lock);
    return count;
}

__declspec(dllexport) int syn_scanner_result_at(
    Scanner *s, int open_only, uint32_t index, uint8_t ip[4], uint16_t *port)
{
    if (!s || !ip || !port) return 0;
    AcquireSRWLockShared(&s->lock);
    scan_target_list_t *list = open_only ? &s->open : &s->alive;
    int ok = index < list->len;
    if (ok) {
        memcpy(ip, list->targets[index].ip, 4);
        *port = list->targets[index].port;
    }
    ReleaseSRWLockShared(&s->lock);
    return ok;
}

__declspec(dllexport) int syn_scanner_total_packets(Scanner *s)
{
    if (!s) return 0;
    AcquireSRWLockShared(&s->lock);
    int total = s->total_packets;
    ReleaseSRWLockShared(&s->lock);
    return total;
}

__declspec(dllexport) void syn_scanner_free(Scanner *s)
{
    if (!s) return;
    syn_scanner_stop(s);
    if (s->rx_thread) CloseHandle(s->rx_thread);
    if (s->tx_thread) CloseHandle(s->tx_thread);
    if (s->rx_stop) CloseHandle(s->rx_stop);
    if (s->tx_stop) CloseHandle(s->tx_stop);
    if (s->quit_event) CloseHandle(s->quit_event);
    list_frees(&s->open);
    list_frees(&s->alive);
    u16_list_frees(&s->ports);
    SynScannerHashSet_Free(s->seen);
    picker_clear(&s->picker);
    free(s->cidr);
    free(s->key);
    free(s);
}
