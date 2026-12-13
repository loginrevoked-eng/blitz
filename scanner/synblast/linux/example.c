#include "pump/ctx.h"
#include "scan.h"

#include <stdio.h>
#include <signal.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include "posix_sync.h"

static volatile sig_atomic_t interrupted;

static void sigint_handler(int signo)
{
    (void)signo;
    interrupted = 1;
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
    int signal_handler_registered = 0;
    struct sigaction old_action;
    struct sigaction action;

    ADD_OPTION(syn_scan_options_init(&ctx.options));
    ADD_OPTION(syn_scan_add_cidr(&ctx.options, "192.168.1.0/24"));
    ADD_OPTION(syn_scan_add_ports(&ctx.options, "22,80,443"));
    ADD_OPTION(syn_scan_add_cooldown_ms(&ctx.options, 1000));
    ADD_OPTION(syn_scan_add_flags(&ctx.options, PICKER_FLAG_NONE));
    ADD_OPTION(syn_scan_add_src_port(&ctx.options, 49152));
    ADD_OPTION(syn_scan_add_pps(&ctx.options, 1000));
    ADD_OPTION(syn_scan_add_tick_ms(&ctx.options, 20));
    ADD_OPTION(syn_scan_add_stat_dashboard(&ctx.options, 0));
    ADD_OPTION(syn_scan_add_stat_update_interval_ms(&ctx.options, 250));
    ADD_OPTION(syn_scan_add_tx_batch_pkts(&ctx.options, 128));

    ADD_OPTION(syn_scan_start(&ctx));

    char config[2048];
    if (syn_scan_format_config(&ctx, config, sizeof(config)) >= 0)
        printf("Scan configuration:\n%s\n", config);

    memset(&action, 0, sizeof(action));
    action.sa_handler = sigint_handler;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, &old_action) != 0) {
        perror("sigaction");
        goto cleanup;
    }
    signal_handler_registered = 1;

    quit_wait_thread = syn_scan_wait_async(&ctx, SYN_SCAN_WAIT_ALL,
                                           INFINITE, INFINITE, INFINITE, 1000);
    if (quit_wait_thread == NULL) {
        fputs("failed to start the asynchronous quit wait\n", stderr);
        goto cleanup;
    }

    while (WaitForSingleObject(quit_wait_thread, 250) == WAIT_TIMEOUT) {
        if (interrupted) {
            syn_scan_stop(&ctx, SYN_SCAN_QUIT_CTRL_C, "SIGINT received");
            interrupted = 0;
        }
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

    char summary[512];
    if (syn_stats_summary_prose(&ctx, summary, sizeof(summary)) >= 0)
        printf("%s\n", summary);

    consume_targets(&ctx);

    exit_code = 0;

cleanup:
    if (signal_handler_registered)
        sigaction(SIGINT, &old_action, NULL);
    if (quit_wait_thread != NULL) {
        WaitForSingleObject(quit_wait_thread, INFINITE);
        CloseHandle(quit_wait_thread);
    }
    syn_scan_ctx_clear(&ctx);
    return exit_code;
}

#undef ADD_OPTION
