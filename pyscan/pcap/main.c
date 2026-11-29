#include "ctx.h"
#include "picker/resume.h"
#include "scanner.h"
#include "stats.h"
#include <stddef.h>
#include <stdio.h>

static SynScanCtx *g_ctx = NULL;

static int write_text(const char *path, const char *data, size_t len)
{
    if (!data || !path || (!data && len > 0)) {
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
    char key[] = "yomomma-needs-a-big-boy";

    u16_list_t ports;
    u16_list_t *ports_p = &ports;
    u16_list_inits(&ports, 4);
    //for (uint16_t port = 1; port < 65353; port++) {
    //    u16_list_push(&ports_p, port);
    //}
    u16_list_push(&ports_p, 3389);

    struct picker_settings ps = picker_settings_init("10.4.81.0/24", 65536, 30000, 0, &ports);
    struct syn_scan_options_t opt = syn_scan_options_init(&ps, key, sizeof(key) - 1, 8080, ports, 1000, 100);

    SynScanCtx ctx;
    syn_scan_inittialize(&ctx, &opt);
    g_ctx = &ctx;
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);

    info("Scanner running. Press Ctrl+C to abort...");

    syn_scan_wait(&ctx, SYN_SCAN_WAIT_ALL, INFINITE, 6000);

    g_ctx = NULL;

    info("Scan complete: %u SYNs sent %u open ports, %u alive responses.", atomic_load_explicit(&ctx.stats.pkts, memory_order_relaxed), ctx.open.len, ctx.alive.len);
    char *rendered = syn_scan_render_open_ports(&ctx);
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

    if (ctx.quit.reason != SYN_SCAN_QUIT_FINISHED) {
        size_t len = 0;
        char *resume_json = IpPicker_DumpBuckets(ctx.picker, &len);
        write_text("resume.json", resume_json, len);
        free(resume_json);
    }

    IpPicker *picker = ctx.picker;
    syn_scan_ctx_clear(&ctx);
    IpPicker_Finalize(picker);

    debug("Scanner exited cleanly.");
    return 0;
}
