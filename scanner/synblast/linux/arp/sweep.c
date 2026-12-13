#include "sweep.h"
#include "../route/route.h"
#include "../scanlogger/scanlogger.h"
#include "packet.h"
#include <limits.h>
#include <pcap/pcap.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef struct {
  pcap_t *tx_capture, *rx_capture;
  const struct route_t *route;
  const cidr_range_t *overlap;
  struct arp_cache_t *cache;
  atomic_int tx_done, stop_tx, tx_failed, rx_failed;
  uint32_t timeout_ms;
} arp_sweep_state_t;
static uint32_t ipv4_from_bytes(const uint8_t ip[4]) {
  return ((uint32_t)ip[0] << 24) | ((uint32_t)ip[1] << 16) |
         ((uint32_t)ip[2] << 8) | ip[3];
}
static int cidr_range_to_text(const cidr_range_t *r, char *out, uint32_t cap) {
  if (!r || !out || !cap || r->start > r->end || r->prefix > 32)
    return 0;
  uint32_t mask = r->prefix ? UINT32_MAX << (32 - r->prefix) : 0;
  if ((r->start & mask) != r->start || r->end != (r->start | ~mask))
    return 0;
  char ip[16];
  if (!ipv4_repr(r->start, ip, sizeof ip))
    return 0;
  int n = snprintf(out, cap, "%s/%u", ip, (unsigned)r->prefix);
  if (n < 0 || (uint32_t)n >= cap) {
    out[0] = 0;
    return 0;
  }
  return 1;
}
static int send_requests(arp_sweep_state_t *s) {
  uint8_t source[4];
  memcpy(source, &s->route->if_addr.ipv4, 4);
  uint32_t src = ipv4_from_bytes(source);
  for (uint64_t v = s->overlap->start; v <= s->overlap->end; ++v) {
    if (atomic_load(&s->stop_tx))
      return 1;
    if ((uint32_t)v == src)
      continue;
    uint32_t a = (uint32_t)v;
    uint8_t dst[4] = {(uint8_t)(a >> 24), (uint8_t)(a >> 16), (uint8_t)(a >> 8),
                      (uint8_t)a};
    struct arp_packet_t req;
    if (arp_build_request(&req, (uint8_t *)s->route->if_addr.mac, source, dst))
      return 1;
    uint8_t frame[60] = {0};
    memcpy(frame, &req, sizeof req);
    if (pcap_sendpacket(s->tx_capture, frame, sizeof frame)) {
      scan_logger_error("ARP request send failed: %s",
                        pcap_geterr(s->tx_capture));
      return 1;
    }
  }
  return 0;
}
static void *arp_tx_worker(void *arg) {
  arp_sweep_state_t *s = arg;
  if (send_requests(s))
    atomic_store(&s->tx_failed, 1);
  atomic_store(&s->tx_done, 1);
  return NULL;
}
static void *arp_rx_worker(void *arg) {
  arp_sweep_state_t *s = arg;
  uint8_t source[4];
  memcpy(source, &s->route->if_addr.ipv4, 4);
  int draining = 0;
  struct timespec drain_start = {0};
  for (;;) {
    if (atomic_load(&s->tx_done)) {
      if (!draining) {
        clock_gettime(CLOCK_MONOTONIC, &drain_start);
        draining = 1;
      }
      struct timespec now;
      clock_gettime(CLOCK_MONOTONIC, &now);
      int64_t elapsed_ns = (int64_t)(now.tv_sec - drain_start.tv_sec) * 1000000000LL +
                           (int64_t)now.tv_nsec - (int64_t)drain_start.tv_nsec;
      if (elapsed_ns >= (int64_t)s->timeout_ms * 1000000LL)
        return NULL;
    }
    struct pcap_pkthdr *h = NULL;
    const u_char *b = NULL;
    int rc = pcap_next_ex(s->rx_capture, &h, &b);
    if (rc == 0) {
      struct timespec pause = {0, 1000000L};
      nanosleep(&pause, NULL);
      continue;
    }
    if (rc < 0) {
      scan_logger_error("ARP reply capture failed: %s",
                        pcap_geterr(s->rx_capture));
      atomic_store(&s->rx_failed, 1);
      atomic_store(&s->stop_tx, 1);
      return NULL;
    }
    struct arp_packet_t reply;
    if (arp_from_wire(&reply, b, h->caplen, ARP_OP_REPLY) ||
        memcmp(reply.arp.tpa, source, 4))
      continue;
    uint32_t ip = ipv4_from_bytes(reply.arp.spa);
    if (ip < s->overlap->start || ip > s->overlap->end)
      continue;
    struct arp_cache_entry_t e = {0};
    memcpy(e.mac, reply.arp.sha, 6);
    if (arp_cache_set(s->cache, ip, e)) {
      scan_logger_error("Failed to store ARP reply in cache");
      atomic_store(&s->rx_failed, 1);
      atomic_store(&s->stop_tx, 1);
      return NULL;
    }
  }
}
static int set_arp_filter(pcap_t *p) {
  struct bpf_program f = {0};
  if (pcap_compile(p, &f, "arp", 1, PCAP_NETMASK_UNKNOWN)) {
    scan_logger_error("ARP filter compile failed: %s", pcap_geterr(p));
    return 1;
  }
  int rc = pcap_setfilter(p, &f);
  pcap_freecode(&f);
  if (rc) {
    scan_logger_error("ARP filter setup failed: %s", pcap_geterr(p));
    return 1;
  }
  return 0;
}
int arp_sweep(const cidr_range_t *target, const cidr_range_t *device,
              struct arp_cache_t *cache, uint32_t timeout) {
  if (!target || !device || !cache || !timeout || timeout > INT_MAX)
    return 1;
  cidr_range_t overlap;
  if (cidr_overlapped(target, device, &overlap) == 1)
    return 0;
  struct route_t route;
  if (!route_load(&route)) {
    scan_logger_error("ARP sweep could not load active route");
    return 1;
  }
  char err[PCAP_ERRBUF_SIZE] = {0};
  pcap_t *tx = pcap_open_live(route.if_name, 65535, 1, 100, err);
  if (!tx) {
    scan_logger_error("ARP sweep could not open %s: %s", route.if_name, err);
    return 1;
  }
  pcap_t *rx = pcap_open_live(route.if_name, 65535, 1, 100, err);
  if (!rx) {
    scan_logger_error("ARP sweep could not open receive handle: %s", err);
    pcap_close(tx);
    return 1;
  }
  if (pcap_setnonblock(rx, 1, err) != 0) {
    scan_logger_error("ARP receive nonblocking setup failed: %s", err);
    pcap_close(rx);
    pcap_close(tx);
    return 1;
  }
  if (pcap_datalink(tx) != DLT_EN10MB || pcap_datalink(rx) != DLT_EN10MB ||
      set_arp_filter(rx)) {
    pcap_close(rx);
    pcap_close(tx);
    return 1;
  }
  arp_sweep_state_t s = {.tx_capture = tx,
                         .rx_capture = rx,
                         .route = &route,
                         .overlap = &overlap,
                         .cache = cache,
                         .timeout_ms = timeout};
  atomic_init(&s.tx_done, 0);
  atomic_init(&s.stop_tx, 0);
  atomic_init(&s.tx_failed, 0);
  atomic_init(&s.rx_failed, 0);
  pthread_t rt, tt;
  if (pthread_create(&rt, NULL, arp_rx_worker, &s)) {
    pcap_close(rx);
    pcap_close(tx);
    return 1;
  }
  if (pthread_create(&tt, NULL, arp_tx_worker, &s)) {
    atomic_store(&s.stop_tx, 1);
    atomic_store(&s.tx_done, 1);
    pthread_join(rt, NULL);
    pcap_close(rx);
    pcap_close(tx);
    return 1;
  }
  pthread_join(tt, NULL);
  pthread_join(rt, NULL);
  int result = atomic_load(&s.tx_failed) || atomic_load(&s.rx_failed);
  char text[20];
  if (cidr_range_to_text(&overlap, text, sizeof text))
    scan_logger_debug("ARP sweep finished for %s", text);
  pcap_close(rx);
  pcap_close(tx);
  return result;
}
