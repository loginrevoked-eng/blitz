#include "scanner_ext.h"
#include "../synblast/packet/config.h"
#include "../synblast/picker/bucket/deser.h"
#include "../synblast/picker/json/json.h"
#include "../synblast/picker/json/value.h"
#include "../synblast/pump/stats.h"
#include "../synblast/route/route.h"
#include "../synblast/logging/logging.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static uint32_t write_completed_buckets(bucket_list_t *buckets, void *userdata)
{
    (void)userdata;
    json_value_t *array = json_value_new(JSON_VALUE_ARRAY, NULL);
    if (array == NULL)
        return 0;
    if (!picker_bucket_list_as_value(buckets, array)) {
        json_value_free(array);
        return 0;
    }

    char *json = json_value_to_json(array);
    json_value_free(array);
    if (json == NULL)
        return 0;

    FILE *file = fopen("completed_buckets.jsonl", "ab");
    if (file == NULL) {
        free(json);
        return 0;
    }
    size_t len = strlen(json);
    int success = fwrite(json, 1, len, file) == len && fputc('\n', file) != EOF;
    if (fclose(file) != 0)
        success = 0;
    free(json);
    return success ? 1u : 0u;
}

static syn_scan_ctx_t *g_ctx = NULL;

static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type)
{
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT) {
        if (g_ctx) {
            syn_scan_trigger_quit(g_ctx, SYN_SCAN_QUIT_CTRL_C, "Ctrl+C pressed by user.");
        }
        return TRUE;
    }
    return FALSE;
}

int main(void)
{
    logging_init();
    //log_set_level(LOG_MANDATORY_INFO);
    char key[] = "yomomma-needs-a-big-boy";
    //char cidr[] = "10.4.81.0/24";
    char cidr[] = "0.0.0.0/0";
    cidr_range_t cidr_range;
    if (!parse_cidr(&cidr_range, cidr)) {
        error("Invalid target CIDR: %s", cidr);
        return 1;
    }
    uint32_t bucket_width = 1u << ((32u - cidr_range.prefix) / 2u);
    uint32_t cooldown_ms = (uint32_t)(((uint64_t)bucket_width * 5000u + 255u) / 256u);

    u16_list_t ports = {0};
    u16_list_t *ports_p = &ports;
    if (u16_list_inits(&ports, 4) != 0 || u16_list_push(&ports_p, 3389) != 0) {
        u16_list_frees(&ports);
        error("Failed to initialize port list.");
        return 1;
    }

    struct picker_settings picker_cfg;
    picker_settings_init(&picker_cfg, cidr, bucket_width, cooldown_ms,
                         PICKER_FLAG_NONE, &ports, write_completed_buckets, NULL);
    struct route_t route;
    if (!route_load(&route)) {
        u16_list_frees(&ports);
        error("No active Ethernet route with a reachable gateway found.");
        return 1;
    }

    syn_scan_options_t packet_cfg;
    syn_options_init(&packet_cfg, &route, 8080, (const uint8_t *)key, sizeof(key) - 1);
    syn_scan_settings_t settings;
    syn_scan_settings_init(&settings, 100000, 0);

    syn_scan_ctx_t ctx;
    if (syn_scan_init_ctx(&ctx, &picker_cfg, &packet_cfg, &settings) != 0) {
        u16_list_frees(&ports);
        error("Failed to initialize scanner context.");
        return 1;
    }
    u16_list_frees(&ports);

    char ctx_info[2048];
    if (syn_ctx_sprintf(&ctx, ctx_info, sizeof(ctx_info)) >= 0)
        info_m(1, "Scan configuration:\n%s", ctx_info);

    g_ctx = &ctx;
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);

    info("Scanner running. Press Ctrl+C to abort...");

    syn_scan_wait(&ctx, SYN_SCAN_WAIT_ALL, INFINITE, 60000);

    g_ctx = NULL;

    info("Scan complete: %u open ports, %u alive responses.", ctx.open.len, ctx.alive.len);
    char *rendered = scanner_ext_render_open_ports(&ctx);
    if (rendered) {
        if (rendered[0] != '\0') {
            info("\n%s", rendered);
        }
        free(rendered);
    }
    char *summary = syn_stats_summary_prose_new(&ctx);
    if (summary) {
        if (summary[0] != '\0') {
            info("\n%s", summary);
        }
        free(summary);
    }

    if (ctx.quit.reason != SYN_SCAN_QUIT_TX_FINISHED) {
        char *resume_json = scanner_ext_dump_picker_state(&ctx.picker);
        if (resume_json != NULL)
            scanner_ext_write_text("resume.json", resume_json, strlen(resume_json));
        free(resume_json);
    }

    syn_scan_ctx_clear(&ctx);

    debug("Scanner got the swagger baby...bye!");
    return 0;
}
