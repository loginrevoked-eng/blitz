#include "pump/ctx.h"
#include "scan.h"

#include <stdio.h>
#include <windows.h>

static SRWLOCK console_context_lock = SRWLOCK_INIT;
static syn_scan_ctx_t *console_context;

static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type)
{
    if (ctrl_type != CTRL_C_EVENT && ctrl_type != CTRL_BREAK_EVENT)
        return FALSE;

    AcquireSRWLockShared(&console_context_lock);
    if (console_context != NULL)
        syn_scan_stop(console_context, SYN_SCAN_QUIT_CTRL_C, "Console control event %lu", (unsigned long)ctrl_type);
    ReleaseSRWLockShared(&console_context_lock);
    return TRUE;
}

static void consume_targets(syn_scan_ctx_t *ctx)
{
    scan_target_t target;
    while (syn_scan_consume_target(ctx, &target)) {
        char address[INET_ADDRSTRLEN];
        if (inet_ntop(AF_INET, target.ip, address, sizeof(address)) != NULL)
            printf("\nopen: %s:%u\n", address, (unsigned)target.port);
    }
}

#define ADD_OPTION(call) do { \
    result = (call); \
    if (result != SYN_SCAN_BUILDER_OK) { \
        fprintf(stderr, "option setup failed (%d): %s\n", (int)result, #call); \
        goto cleanup; \
    } \
} while (0)

int main(void)
{
    scan_logger_set_off();

    syn_scan_ctx_t ctx = {0};
    syn_scan_builder_result_t result;
    int exit_code = 1;
    HANDLE quit_wait_thread = NULL;
    BOOL ctrl_handler_registered = FALSE;
    static const uint8_t scan_key[] = "replace-with-an-app-specific-key";

    ADD_OPTION(syn_scan_options_init(&ctx.options));
    ADD_OPTION(syn_scan_add_cidr(&ctx.options, "192.168.1.0/24"));
    ADD_OPTION(syn_scan_add_ports(&ctx.options, "22,80,443"));
    ADD_OPTION(syn_scan_add_cooldown_ms(&ctx.options, 1000));
    ADD_OPTION(syn_scan_add_flags(&ctx.options, PICKER_FLAG_NONE));
    ADD_OPTION(syn_scan_add_src_port(&ctx.options, 49152));
    ADD_OPTION(syn_scan_add_key(&ctx.options, scan_key, sizeof(scan_key) - 1));
    ADD_OPTION(syn_scan_add_pps(&ctx.options, 1000));
    ADD_OPTION(syn_scan_add_tick_ms(&ctx.options, 20));
    ADD_OPTION(syn_scan_add_stat_dashboard(&ctx.options, 0));
    ADD_OPTION(syn_scan_add_stat_update_interval_ms(&ctx.options, 250));
    ADD_OPTION(syn_scan_add_tx_batch_pkts(&ctx.options, 128));

    ADD_OPTION(syn_scan_start(&ctx));

    char config[2048];
    if (syn_scan_format_config(&ctx, config, sizeof(config)) >= 0)
        printf("Scan configuration:\n%s\n", config);

    AcquireSRWLockExclusive(&console_context_lock);
    console_context = &ctx;
    ReleaseSRWLockExclusive(&console_context_lock);
    ctrl_handler_registered = SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
    if (!ctrl_handler_registered) {
        fputs("failed to register the console control handler\n", stderr);
        goto cleanup;
    }

    quit_wait_thread = syn_scan_wait_async(&ctx, SYN_SCAN_WAIT_ALL,
                                           INFINITE, INFINITE, INFINITE, 1000);
    if (quit_wait_thread == NULL) {
        fputs("failed to start the asynchronous quit wait\n", stderr);
        goto cleanup;
    }

    while (WaitForSingleObject(quit_wait_thread, 250) == WAIT_TIMEOUT) {
        char stats[512];
        if (syn_scan_format_stats(&ctx, stats, sizeof(stats)) >= 0) {
            printf("\r\x1b[2K%s", stats);
            fflush(stdout);
        }
        consume_targets(&ctx);
    }
    WaitForSingleObject(quit_wait_thread, INFINITE);
    DWORD quit_wait_result = 1;
    GetExitCodeThread(quit_wait_thread, &quit_wait_result);
    CloseHandle(quit_wait_thread);
    quit_wait_thread = NULL;
    putchar('\n');

    if (quit_wait_result != 0) {
        fputs("asynchronous quit wait failed\n", stderr);
        goto cleanup;
    }

    char stats[512];
    if (syn_scan_format_stats(&ctx, stats, sizeof(stats)) >= 0)
        printf("%s\n", stats);

    consume_targets(&ctx);

    exit_code = 0;

cleanup:
    AcquireSRWLockExclusive(&console_context_lock);
    console_context = NULL;
    ReleaseSRWLockExclusive(&console_context_lock);
    if (ctrl_handler_registered)
        SetConsoleCtrlHandler(console_ctrl_handler, FALSE);
    if (quit_wait_thread != NULL) {
        WaitForSingleObject(quit_wait_thread, INFINITE);
        CloseHandle(quit_wait_thread);
    }
    syn_scan_ctx_clear(&ctx);
    return exit_code;
}

#undef ADD_OPTION
