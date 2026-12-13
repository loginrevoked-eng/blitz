#ifndef COOKIE_H
#define COOKIE_H

#include "pkt.h"
#include <stddef.h>
#include <stdint.h>


void sign_packet(struct eth_hdr_t *eth, const uint8_t *key, size_t key_len);
int check_cookie(const struct eth_hdr_t *reply, const uint8_t *key, size_t key_len);

#endif
