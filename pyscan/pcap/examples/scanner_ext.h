#ifndef SCANNER_EXT_H
#define SCANNER_EXT_H

#include "../synblast/pump/ctx.h"

void picker_settings_init(struct picker_settings *settings, char *cidr,
                          uint32_t bucket_width, uint32_t cooldown_ms,
                          picker_flags_t flags, u16_list_t *ports,
                          picker_beol_cb_t beol_cb, void *beol_userdata);
void syn_scan_settings_init(syn_scan_settings_t *settings, uint32_t pps,
                            uint32_t tick_ms);

int scanner_ext_write_text(const char *path, const char *data, size_t len);
char *scanner_ext_render_open_ports(syn_scan_ctx_t *ctx);
char *scanner_ext_dump_picker_state(picker_t *picker);

#endif
