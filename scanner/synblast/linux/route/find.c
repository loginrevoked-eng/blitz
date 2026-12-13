#include "find.h"
#include "../scanlogger/scanlogger.h"
#include <arpa/inet.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <net/if_arp.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>

static int iface_ipv4(int fd, const char *name, unsigned long request, uint32_t *out) {
    struct ifreq ifr; memset(&ifr, 0, sizeof(ifr));
    size_t n = strnlen(name, sizeof(ifr.ifr_name) - 1);
    memcpy(ifr.ifr_name, name, n);
    if (ioctl(fd, request, &ifr) < 0) return 0;
    *out = ((struct sockaddr_in *)&ifr.ifr_addr)->sin_addr.s_addr;
    return 1;
}

bool route_load(struct route_t *r) {
    if (!r) return false;
    memset(r, 0, sizeof(*r));
    FILE *f = fopen("/proc/net/route", "r");
    if (!f) { scan_logger_error("Cannot read /proc/net/route"); return false; }
    char line[512], iface[IFNAMSIZ]; unsigned long dest, gateway, flags, mask;
    (void)fgets(line, sizeof(line), f);
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%15s %lx %lx %lx %*d %*d %*d %lx", iface, &dest, &gateway, &flags, &mask) != 5) continue;
        if (dest == 0 && (flags & 1) && gateway != 0) {
            snprintf(r->if_name, sizeof(r->if_name), "%s", iface);
            r->gw_addr.ipv4 = (uint32_t)gateway;
            r->if_addr.netmask = (uint32_t)mask;
            found = 1; break;
        }
    }
    fclose(f);
    if (!found) { scan_logger_error("No default IPv4 gateway route found"); return false; }
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    struct ifreq ifr; memset(&ifr, 0, sizeof(ifr));
    memcpy(ifr.ifr_name, r->if_name, strnlen(r->if_name, sizeof(ifr.ifr_name) - 1));
    if (ioctl(fd, SIOCGIFHWADDR, &ifr) < 0) { close(fd); return false; }
    memcpy(r->if_addr.mac, ifr.ifr_hwaddr.sa_data, 6);
    if (!iface_ipv4(fd, r->if_name, SIOCGIFADDR, &r->if_addr.ipv4) ||
        !iface_ipv4(fd, r->if_name, SIOCGIFNETMASK, &r->if_addr.netmask)) { close(fd); return false; }
    struct arpreq ar; memset(&ar, 0, sizeof(ar));
    struct sockaddr_in *pa = (struct sockaddr_in *)&ar.arp_pa;
    pa->sin_family = AF_INET; pa->sin_addr.s_addr = r->gw_addr.ipv4;
    memcpy(ar.arp_dev, r->if_name, strnlen(r->if_name, sizeof(ar.arp_dev) - 1));
    if (ioctl(fd, SIOCGARP, &ar) == 0 && (ar.arp_flags & ATF_COM)) memcpy(r->gw_addr.mac, ar.arp_ha.sa_data, 6);
    close(fd);
    return true;
}
