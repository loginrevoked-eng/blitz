#ifndef SYNBLAST_PUMP_METHODS_H
#define SYNBLAST_PUMP_METHODS_H

#include <stdbool.h>
#include <stdint.h>

#include "ctx.h"

typedef struct route_t syn_scan_route_t;
typedef scan_target_list_t syn_scan_target_list_t;

/* Route is copied. Set it before starting the context. */
int syn_scan_ctx_use_route(syn_scan_ctx_t *ctx, const syn_scan_route_t *route);
/* Queue must be empty at start. It is borrowed and never freed by Synblast. */
int syn_scan_use_queue(syn_scan_ctx_t *ctx, syn_scan_target_list_t *queue);
/* Stop TX and RX immediately, without the normal reply-drain grace period. */
void syn_scan_abort(syn_scan_ctx_t *ctx);
int syn_scan_pause_tx(syn_scan_ctx_t *ctx);
int syn_scan_resume_tx(syn_scan_ctx_t *ctx);
bool syn_scan_queue_empty(syn_scan_ctx_t *ctx);
/* Restart only after the previous wait operation has completed. Clears queued results. */
int syn_scan_restart(syn_scan_ctx_t *ctx);
uint64_t syn_scan_calculate_epps(syn_scan_ctx_t *ctx);

#endif
