#include "scanner_ext.h"

#include "../synblast/pump/list.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void picker_settings_init(struct picker_settings *settings, char *cidr,
                          uint32_t bucket_width, uint32_t cooldown_ms,
                          picker_flags_t flags, u16_list_t *ports,
                          picker_beol_cb_t beol_cb, void *beol_userdata)
{
    if (settings == NULL)
        return;

    settings->cidr = cidr;
    settings->bucket_width = bucket_width;
    settings->cooldown = cooldown_ms;
    settings->flags = flags;
    settings->ports = ports;
    settings->beol_cb = beol_cb;
    settings->beol_userdata = beol_userdata;
}

void syn_scan_settings_init(syn_scan_settings_t *settings, uint32_t pps,
                            uint32_t tick_ms)
{
    if (settings == NULL)
        return;

    settings->pps = pps;
    settings->tick_ms = tick_ms;
}

int scanner_ext_write_text(const char *path, const char *data, size_t len)
{
    if (!data || !path) {
        return 0;
    }

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return 0;
    }

    size_t written = (len > 0) ? fwrite(data, 1, len, fp) : 0;
    fclose(fp);

    return written == len;
}

static uint32_t render_open_ports_buf(syn_scan_ctx_t *ctx, char *out, uint32_t cap)
{
    if (!ctx || !out || cap == 0) {
        return 0;
    }

    uint32_t offset = 0;
    out[0] = '\0';

    const scan_target_t *res = scl_getlast(&ctx->open);
    while (res != NULL) {
        char ip_str[INET_ADDRSTRLEN] = {0};
        inet_ntop(AF_INET, res->ip, ip_str, sizeof(ip_str));

        if (offset < cap) {
            int written = snprintf(out + offset, cap - offset, "OPEN -> %s:%u\n", ip_str, res->port);
            if (written > 0) {
                offset += (uint32_t)written < (cap - offset) ? (uint32_t)written : (cap - offset - 1);
            }
        }

        if (res == ctx->open.targets)
            break;
        --res;
    }

    return offset;
}

char *scanner_ext_render_open_ports(syn_scan_ctx_t *ctx)
{
    if (ctx == NULL)
        return NULL;

    uint32_t cap = ctx->open.len * 32u + 1u;
    char *out = (char *)malloc(cap);
    if (out == NULL)
        return NULL;
    render_open_ports_buf(ctx, out, cap);
    return out;
}

char *scanner_ext_dump_picker_state(picker_t *picker)
{
    uint32_t cap = 4096;
    for (;;) {
        char *out = (char *)malloc(cap);
        if (out == NULL)
            return NULL;
        if (picker_dump_state(picker, out, cap) == PICKER_OK)
            return out;

        picker_error_t error = picker_get_error(picker);
        free(out);
        if (error != PICKER_ERROR_BUFFER_TOO_SMALL || cap > UINT32_MAX / 2)
            return NULL;
        cap *= 2;
    }
}
