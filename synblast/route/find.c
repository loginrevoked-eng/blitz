#include "find.h"
#include "../scanlogger/scanlogger.h"

#include <winsock2.h>
#include <iphlpapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")

static PIP_ADAPTER_ADDRESSES fetch_adapters(void)
{
    ULONG buf_len = 15000;
    PIP_ADAPTER_ADDRESSES adapters = (PIP_ADAPTER_ADDRESSES)malloc(buf_len);
    if (!adapters) {
        scan_logger_error("Failed to allocate adapter buffer");
        return NULL;
    }

    ULONG flags = GAA_FLAG_SKIP_ANYCAST |
                  GAA_FLAG_SKIP_MULTICAST |
                  GAA_FLAG_SKIP_DNS_SERVER |
                  GAA_FLAG_INCLUDE_GATEWAYS;

    ULONG ret = GetAdaptersAddresses(AF_INET, flags, NULL, adapters, &buf_len);
    if (ret == ERROR_BUFFER_OVERFLOW) {
        free(adapters);
        adapters = (PIP_ADAPTER_ADDRESSES)malloc(buf_len);
        if (!adapters) {
            scan_logger_error("Failed to reallocate adapter buffer");
            return NULL;
        }
        ret = GetAdaptersAddresses(AF_INET, flags, NULL, adapters, &buf_len);
    }

    if (ret != ERROR_SUCCESS) {
        scan_logger_error("GetAdaptersAddresses failed with error code %lu", ret);
        free(adapters);
        return NULL;
    }

    return adapters;
}

static bool extract_unicast_ipv4(PIP_ADAPTER_ADDRESSES adapter, uint32_t *ipv4, uint32_t *netmask)
{
    for (PIP_ADAPTER_UNICAST_ADDRESS ua = adapter->FirstUnicastAddress; ua != NULL; ua = ua->Next) {
        if (ua->Address.lpSockaddr->sa_family != AF_INET) {
            continue;
        }

        struct sockaddr_in *sa_in = (struct sockaddr_in *)ua->Address.lpSockaddr;
        *ipv4 = sa_in->sin_addr.s_addr;

        ULONG mask = 0;
        if (ConvertLengthToIpv4Mask(ua->OnLinkPrefixLength, &mask) == NO_ERROR) {
            *netmask = (uint32_t)mask;
        }
        return *ipv4 != 0;
    }

    return false;
}

static uint32_t extract_gateway_ipv4(PIP_ADAPTER_ADDRESSES adapter)
{
    for (PIP_ADAPTER_GATEWAY_ADDRESS_LH ga = adapter->FirstGatewayAddress; ga != NULL; ga = ga->Next) {
        if (ga->Address.lpSockaddr->sa_family == AF_INET) {
            struct sockaddr_in *sa_in = (struct sockaddr_in *)ga->Address.lpSockaddr;
            return sa_in->sin_addr.s_addr;
        }
    }

    return 0;
}

static bool resolve_mac(uint32_t dst_ip, uint32_t src_ip, uint8_t mac_out[6])
{
    ULONG mac[2] = {0};
    ULONG mac_len = 6;
    if (SendARP((IPAddr)dst_ip, (IPAddr)src_ip, mac, &mac_len) != NO_ERROR || mac_len != 6) {
        return false;
    }

    memcpy(mac_out, mac, 6);
    return true;
}

static PIP_ADAPTER_ADDRESSES find_eth_adapter(PIP_ADAPTER_ADDRESSES adapters, struct route_t *r)
{
    for (PIP_ADAPTER_ADDRESSES curr = adapters; curr != NULL; curr = curr->Next) {
        if (curr->IfType != IF_TYPE_ETHERNET_CSMACD ||
            curr->OperStatus != IfOperStatusUp ||
            !curr->FirstGatewayAddress) {
            continue;
        }

        uint32_t ipv4 = 0;
        uint32_t netmask = 0;
        if (!extract_unicast_ipv4(curr, &ipv4, &netmask)) {
            continue;
        }

        snprintf(r->if_name, sizeof(r->if_name), "\\Device\\NPF_%s", curr->AdapterName);
        memcpy(r->if_addr.mac, curr->PhysicalAddress, sizeof(r->if_addr.mac));
        r->if_addr.ipv4 = ipv4;
        r->if_addr.netmask = netmask;
        return curr;
    }

    return NULL;
}

static bool fill_gateway(PIP_ADAPTER_ADDRESSES adapter, struct route_t *r)
{
    uint32_t gw_ipv4 = extract_gateway_ipv4(adapter);
    if (gw_ipv4 == 0) {
        return false;
    }

    if (!resolve_mac(gw_ipv4, r->if_addr.ipv4, r->gw_addr.mac)) {
        scan_logger_error("SendARP failed for gateway on %s", r->if_name);
        return false;
    }

    r->gw_addr.ipv4 = gw_ipv4;
    return true;
}

bool route_load(struct route_t *r)
{
    if (!r) {
        return false;
    }
    memset(r, 0, sizeof(*r));

    PIP_ADAPTER_ADDRESSES adapters = fetch_adapters();
    if (!adapters) {
        return false;
    }

    PIP_ADAPTER_ADDRESSES eth = find_eth_adapter(adapters, r);
    bool ok = (eth != NULL) && fill_gateway(eth, r);

    free(adapters);
    return ok;
}
