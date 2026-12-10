#ifndef SYNBLAST_PUMP_METHODS_INTERNAL_H
#define SYNBLAST_PUMP_METHODS_INTERNAL_H

#include "ctx.h"

int syn_scan_tx_pause_point(syn_scan_ctx_t *ctx);
void syn_scan_tx_pause_wake(syn_scan_ctx_t *ctx);
void syn_scan_stop_picker(syn_scan_ctx_t *ctx);

#endif
