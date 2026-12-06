
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "core/core.h"            /* pulls in uv.h before windows.h */
#include "cmdline/cmdline.h"
#include "cmdline/getters.h"
#include "core/logger/logger.h"

typedef struct {
    MoolahCli *parser;
    const char *script_dir;
    uint32_t max_coro;
    unsigned op_timeout_ms;
    const char *cidr;
    const char *ports;
    uint32_t cooldown_ms;
    uint16_t src_port;
    const char *scan_key;
    uint32_t pps;
    uint32_t tick_ms;
    int stat_dashboard;
    uint32_t stat_update_interval_ms;
    uint32_t tx_batch_pkts;
} cli_args_t;

static const cli_args_t default_args = {
    .parser                  = NULL,
    .script_dir              = "scripts",
    .max_coro                = 256,
    .op_timeout_ms           = 5000,
    .cidr                    = "192.168.1.0/24",
    .ports                   = "22,80,443",
    .cooldown_ms             = 1000,
    .src_port                = 49152,
    .scan_key                = "replace-with-an-app-specific-key",
    .pps                     = 100000,
    .tick_ms                 = 20,
    .stat_dashboard          = 0,
    .stat_update_interval_ms = 250,
    .tx_batch_pkts           = 1024,
};

static bool parse_args(int argc, char **argv, cli_args_t *out)
{
    *out = default_args;
    out->parser = MoolahCliNew(argv[0], "Core scanner options", MOOLAHCLI_REMOVE_BUILTINS, argv);
    if (!out->parser) {
        core_logger_error("could not initialize command-line parser");
        return false;
    }

    MoolahValue script_dir_default = { .kind = MOOLAH_VALUE_STRING, .s = (char *)out->script_dir };
    MoolahValue max_coro_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->max_coro };
    MoolahValue timeout_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->op_timeout_ms };
    MoolahValue cidr_default = { .kind = MOOLAH_VALUE_STRING, .s = (char *)out->cidr };
    MoolahValue ports_default = { .kind = MOOLAH_VALUE_STRING, .s = (char *)out->ports };
    MoolahValue cooldown_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->cooldown_ms };
    MoolahValue src_port_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->src_port };
    MoolahValue key_default = { .kind = MOOLAH_VALUE_STRING, .s = (char *)out->scan_key };
    MoolahValue pps_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->pps };
    MoolahValue tick_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->tick_ms };
    MoolahValue dashboard_default = { .kind = MOOLAH_VALUE_BOOL, .b = out->stat_dashboard ? MOOLAH_TRUE : MOOLAH_FALSE };
    MoolahValue stat_interval_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->stat_update_interval_ms };
    MoolahValue batch_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->tx_batch_pkts };

    MoolahCliAdd(out->parser, MOOLAHCLI_OPT_STR, "script-dir", "--script-dir", NULL, "Directory containing Lua scripts (default: scripts)", 0, NULL, &script_dir_default, NULL);
    MoolahCliAdd(out->parser, MOOLAHCLI_OPT_LONG, "max-coro", "--max-coro", NULL, "Maximum concurrent script actions (default: 256)", 0, NULL, &max_coro_default, NULL);
    MoolahCliAdd(out->parser, MOOLAHCLI_OPT_LONG, "timeout", "--timeout", NULL, "Per-operation TCP timeout in milliseconds (default: 5000)", 0, NULL, &timeout_default, NULL);
    MoolahCliAdd(out->parser, MOOLAHCLI_OPT_STR, "cidr", "--cidr", "-c", "IPv4 CIDR range to scan", 0, NULL, &cidr_default, NULL);
    MoolahCliAdd(out->parser, MOOLAHCLI_OPT_STR, "ports", "--ports", "-p", "Comma-separated destination ports", 0, NULL, &ports_default, NULL);
    MoolahCliAdd(out->parser, MOOLAHCLI_OPT_LONG, "cooldown", "--cooldown", NULL, "Picker cooldown in milliseconds (default: 1000)", 0, NULL, &cooldown_default, NULL);
    MoolahCliAdd(out->parser, MOOLAHCLI_OPT_LONG, "src-port", "--src-port", NULL, "Scanner source port (default: 49152)", 0, NULL, &src_port_default, NULL);
    MoolahCliAdd(out->parser, MOOLAHCLI_OPT_STR, "key", "--key", "-k", "Packet cookie key", 0, NULL, &key_default, NULL);
    MoolahCliAdd(out->parser, MOOLAHCLI_OPT_LONG, "pps", "--pps", NULL, "SYN packet rate (default: 1000)", 0, NULL, &pps_default, NULL);
    MoolahCliAdd(out->parser, MOOLAHCLI_OPT_LONG, "tick", "--tick", NULL, "Scanner tick interval in milliseconds (default: 20)", 0, NULL, &tick_default, NULL);
    MoolahCliAdd(out->parser, MOOLAHCLI_OPT_BOOL, "dashboard", "--dashboard", NULL, "Enable the scanner stats dashboard", 0, NULL, &dashboard_default, NULL);
    MoolahCliAdd(out->parser, MOOLAHCLI_OPT_LONG, "stat-interval", "--stat-interval", NULL, "Dashboard update interval in milliseconds (default: 250)", 0, NULL, &stat_interval_default, NULL);
    MoolahCliAdd(out->parser, MOOLAHCLI_OPT_LONG, "batch", "--batch", NULL, "Transmit batch size (default: 128)", 0, NULL, &batch_default, NULL);

    MoolahCliParse(out->parser, argc, argv);

    out->script_dir = MoolahValueGetString(MoolahCliGet(out->parser, "script-dir"));
    out->max_coro = (uint32_t)MoolahValueGetLong(MoolahCliGet(out->parser, "max-coro"));
    out->op_timeout_ms = (unsigned)MoolahValueGetLong(MoolahCliGet(out->parser, "timeout"));
    out->cidr = MoolahValueGetString(MoolahCliGet(out->parser, "cidr"));
    out->ports = MoolahValueGetString(MoolahCliGet(out->parser, "ports"));
    out->cooldown_ms = (uint32_t)MoolahValueGetLong(MoolahCliGet(out->parser, "cooldown"));
    out->src_port = (uint16_t)MoolahValueGetLong(MoolahCliGet(out->parser, "src-port"));
    out->scan_key = MoolahValueGetString(MoolahCliGet(out->parser, "key"));
    out->pps = (uint32_t)MoolahValueGetLong(MoolahCliGet(out->parser, "pps"));
    out->tick_ms = (uint32_t)MoolahValueGetLong(MoolahCliGet(out->parser, "tick"));
    out->stat_dashboard = MoolahValueGetBool(MoolahCliGet(out->parser, "dashboard")) == MOOLAH_TRUE;
    out->stat_update_interval_ms = (uint32_t)MoolahValueGetLong(MoolahCliGet(out->parser, "stat-interval"));
    out->tx_batch_pkts = (uint32_t)MoolahValueGetLong(MoolahCliGet(out->parser, "batch"));

    return true;
}

/* set only while the scan can be stopped */
static _Atomic(core_t *) console_core;

static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type)
{
    core_logger_info("\nUser interrupted the session...with %lu\n", ctrl_type);
    if (ctrl_type != CTRL_C_EVENT && ctrl_type != CTRL_BREAK_EVENT)
        return FALSE;

    core_t *c = atomic_load(&console_core);
    if (c != NULL)
        core_stop_scan(c, (unsigned long)ctrl_type);
    return TRUE;
}

/* must run before core_destroy */
static void console_unregister(void)
{
    atomic_store(&console_core, NULL);
    SetConsoleCtrlHandler(console_ctrl_handler, FALSE);
}

int main(int argc, char **argv)
{
    core_logger_init(CORE_LOGGER_INFO);
    core_logger_enable_colored_tags();
    //FILE *logs = fopen("scanres.txt", "w");
    //if(logs) core_logger_set_file(logs);
    cli_args_t args;
    if (!parse_args(argc, argv, &args)) return 2;

    core_t core;
    if (!core_init(&core, args.script_dir, args.max_coro, args.op_timeout_ms)) {
        core_logger_error("core initialization failed: %s (%s)", core_error_name(core.last_error), core_error_to_string(core.last_error));
        MoolahCliDestroy(args.parser);
        core_destroy(&core);
        return 1;
    }

    if (!core_init_scanner(&core, args.cidr, args.ports, args.cooldown_ms, PICKER_FLAG_NONE, args.src_port, (const uint8_t *)args.scan_key, strlen(args.scan_key), args.pps, args.tick_ms, args.stat_dashboard, args.stat_update_interval_ms, args.tx_batch_pkts)) {
        core_logger_error("scanner initialization failed: %s (%s)", core_error_name(core.last_error), core_error_to_string(core.last_error));
        MoolahCliDestroy(args.parser);
        core_destroy(&core);
        return 1;
    }
    MoolahCliDestroy(args.parser);
    args.parser = NULL;
    atomic_store(&console_core, &core);
    if (!SetConsoleCtrlHandler(console_ctrl_handler, TRUE))
    {
        core_logger_error("failed to register the console control handler");
        atomic_store(&console_core, NULL);
        core_destroy(&core);
        return 1;
    }

    if (!core_start(&core))
    {
        core_logger_error("core start failed: %s (%s)", core_error_name(core.last_error), core_error_to_string(core.last_error));
        console_unregister();
        core_destroy(&core);
        return 1;
    }

    core_run(&core);

    console_unregister();
    return core_destroy(&core) ? 0 : 1;
}
