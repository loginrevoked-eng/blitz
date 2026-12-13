
#include <stdatomic.h>
#include <stdbool.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ini.h>

#ifdef _WIN32
#include "core/win32/core.h"
#include "core/win32/logger/logger.h"
#else
#include "core/linux/core.h"
#include "core/linux/dryruns.h"
#include "core/linux/logger/logger.h"
#endif
#include "cmdline/cmdline.h"
#include "cmdline/getters.h"
#ifdef _WIN32
#include "synblast/win32/scanlogger/scanlogger.h"
#else
#include "synblast/linux/scanlogger/scanlogger.h"
#endif

typedef struct {
    int major;
    int minor;
    int patch;
} version_t;

static void print_version_and_exit(MoolahCliContext *ctx)
{
    const version_t *version = MoolahCliGetUserData(ctx);
    if (!version) exit(EXIT_FAILURE);
    printf("sqwidward %d.%d.%d\n", version->major, version->minor,
           version->patch);
    exit(EXIT_SUCCESS);
}

typedef struct {
    const char *script_dir;
    const char *script;
    const char *test_script;
    const char *modules_dir;
    const char *module;
    const char *sclog_level;
    const char *corelog_level;
    const char *log_file;
    int sandboxed;
    int enable_status;
    uint32_t max_coro;
    unsigned op_timeout_ms;
    uint32_t lua_hotloop_threshold;
    const char *cidr;
    const char *ports;
    uint32_t cooldown_ms;
    uint16_t src_port;
    uint32_t pps;
    uint32_t tick_ms;
    int stat_dashboard;
    uint32_t stat_update_interval_ms;
    uint32_t tx_batch_pkts;
    int drop_source_port;
    char *owned_config_strings[9];
} configuration_t;

static void print_summary(core_t *core)
{
    char summary[1024];
    if (core_stats_summary(core, summary, sizeof(summary)) >= 0)
        core_logger_info("%s", summary);
}

static const configuration_t default_configuration = {
    .script_dir              = NULL,
    .script                  = NULL,
    .modules_dir             = NULL,
    .module                  = NULL,
    .sclog_level             = "off",
    .corelog_level           = "info",
    .sandboxed               = 0,
    .enable_status           = 0,
    .max_coro                = 256,
    .op_timeout_ms           = 5000,
    .lua_hotloop_threshold   = 56,
    .cidr                    = "192.168.1.0/24",
    .ports                   = "22,80,443",
    .cooldown_ms             = 1000,
    .src_port                = 49152,
    .pps                     = 100000,
    .tick_ms                 = 20,
    .stat_dashboard          = 0,
    .stat_update_interval_ms = 250,
    .tx_batch_pkts           = 1024,
    .drop_source_port        = 1,
};

static int assign_config_string(configuration_t *config, unsigned slot,
                                const char **destination, const char *value)
{
    char *copy = strdup(value);
    if (!copy) return 0;
    free(config->owned_config_strings[slot]);
    config->owned_config_strings[slot] = copy;
    *destination = copy;
    return 1;
}

static int parse_config_bool(const char *value, int *out)
{
    if (strcmp(value, "true") == 0 || strcmp(value, "1") == 0) {
        *out = 1;
        return 1;
    }
    if (strcmp(value, "false") == 0 || strcmp(value, "0") == 0) {
        *out = 0;
        return 1;
    }
    return 0;
}

static int parse_config_uint(const char *value, uint64_t maximum, uint64_t *out)
{
    if (!value[0] || value[0] == '-') return 0;
    errno = 0;
    char *end = NULL;
    unsigned long long parsed = strtoull(value, &end, 10);
    if (errno || !end || *end || parsed > maximum) return 0;
    *out = (uint64_t)parsed;
    return 1;
}

static int config_handler(void *userdata, const char *section,
                          const char *name, const char *value)
{
    (void)section;
    configuration_t *config = userdata;
    uint64_t number;

    if (strcasecmp(name, "script_dir") == 0)
        return assign_config_string(config, 0, &config->script_dir, value);
    if (strcasecmp(name, "script") == 0) {
        if (!value[0]) return 1;
        return assign_config_string(config, 1, &config->script, value);
    }
    if (strcasecmp(name, "modules_dir") == 0) {
        if (!value[0]) return 1;
        return assign_config_string(config, 6, &config->modules_dir, value);
    }
    if (strcasecmp(name, "module") == 0) {
        if (!value[0]) return 1;
        return assign_config_string(config, 7, &config->module, value);
    }
    if (strcasecmp(name, "log_file") == 0) {
        if (!value[0]) {
            config->log_file = NULL;
            return 1;
        }
        return assign_config_string(config, 8, &config->log_file, value);
    }
    if (strcasecmp(name, "sclog_level") == 0)
        return assign_config_string(config, 2, &config->sclog_level, value);
    if (strcasecmp(name, "corelog_level") == 0)
        return assign_config_string(config, 3, &config->corelog_level, value);
    if (strcasecmp(name, "cidr") == 0)
        return assign_config_string(config, 4, &config->cidr, value);
    if (strcasecmp(name, "ports") == 0)
        return assign_config_string(config, 5, &config->ports, value);
    if (strcasecmp(name, "sandboxed") == 0)
        return parse_config_bool(value, &config->sandboxed);
    if (strcasecmp(name, "enable_status") == 0)
        return parse_config_bool(value, &config->enable_status);
    if (strcasecmp(name, "stat_dashboard") == 0)
        return parse_config_bool(value, &config->stat_dashboard);
    if (strcasecmp(name, "drop_source_port") == 0)
        return parse_config_bool(value, &config->drop_source_port);

    if (strcasecmp(name, "max_coro") == 0) {
        if (!parse_config_uint(value, UINT32_MAX, &number)) return 0;
        config->max_coro = (uint32_t)number;
        return 1;
    }
    if (strcasecmp(name, "op_timeout_ms") == 0) {
        if (!parse_config_uint(value, UINT_MAX, &number)) return 0;
        config->op_timeout_ms = (unsigned)number;
        return 1;
    }
    if (strcasecmp(name, "lua_hotloop_threshold") == 0) {
        if (!parse_config_uint(value, 1000000, &number) || number == 0) return 0;
        config->lua_hotloop_threshold = (uint32_t)number;
        return 1;
    }
    if (strcasecmp(name, "cooldown_ms") == 0) {
        if (!parse_config_uint(value, UINT32_MAX, &number)) return 0;
        config->cooldown_ms = (uint32_t)number;
        return 1;
    }
    if (strcasecmp(name, "src_port") == 0) {
        if (!parse_config_uint(value, UINT16_MAX, &number) || number == 0) return 0;
        config->src_port = (uint16_t)number;
        return 1;
    }
    if (strcasecmp(name, "pps") == 0) {
        if (!parse_config_uint(value, UINT32_MAX, &number)) return 0;
        config->pps = (uint32_t)number;
        return 1;
    }
    if (strcasecmp(name, "tick_ms") == 0) {
        if (!parse_config_uint(value, UINT32_MAX, &number)) return 0;
        config->tick_ms = (uint32_t)number;
        return 1;
    }
    if (strcasecmp(name, "stat_update_interval_ms") == 0) {
        if (!parse_config_uint(value, UINT32_MAX, &number)) return 0;
        config->stat_update_interval_ms = (uint32_t)number;
        return 1;
    }
    if (strcasecmp(name, "tx_batch_pkts") == 0) {
        if (!parse_config_uint(value, UINT32_MAX, &number)) return 0;
        config->tx_batch_pkts = (uint32_t)number;
        return 1;
    }
    core_logger_error("unknown scan.conf setting: %s", name);
    return 0;
}

static bool load_config(configuration_t *config, const char *path)
{
    int line = ini_parse(path, config_handler, config);
    if (line != 0) {
        if (line < 0)
            core_logger_error("could not read config file: %s", path);
        else
            core_logger_error("invalid config in %s at line %d", path, line);
        return false;
    }
    return true;
}

static void clear_config(configuration_t *config)
{
    if (!config) return;
    for (size_t i = 0; i < sizeof(config->owned_config_strings) /
                            sizeof(config->owned_config_strings[0]); i++)
        free(config->owned_config_strings[i]);
    memset(config->owned_config_strings, 0, sizeof(config->owned_config_strings));
}

static bool parse_config(int argc, char **argv, char *config_file, configuration_t *out,
                       MoolahCli *parser, version_t *version)
{
    *out = default_configuration;
    MoolahCliSetUserData(parser, version);
    if (!load_config(out, config_file)) return false;

    MoolahValue script_dir_default = { .kind = MOOLAH_VALUE_STRING, .s = (char *)out->script_dir };
    MoolahValue sclog_default = { .kind = MOOLAH_VALUE_STRING, .s = (char *)out->sclog_level };
    MoolahValue corelog_default = { .kind = MOOLAH_VALUE_STRING, .s = (char *)out->corelog_level };
    MoolahValue sandboxed_default = { .kind = MOOLAH_VALUE_BOOL, .b = out->sandboxed ? MOOLAH_TRUE : MOOLAH_FALSE };
    MoolahValue status_default = { .kind = MOOLAH_VALUE_BOOL, .b = out->enable_status ? MOOLAH_TRUE : MOOLAH_FALSE };
    MoolahValue max_coro_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->max_coro };
    MoolahValue timeout_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->op_timeout_ms };
    MoolahValue hotloop_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->lua_hotloop_threshold };
    MoolahValue cidr_default = { .kind = MOOLAH_VALUE_STRING, .s = (char *)out->cidr };
    MoolahValue ports_default = { .kind = MOOLAH_VALUE_STRING, .s = (char *)out->ports };
    MoolahValue cooldown_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->cooldown_ms };
    MoolahValue src_port_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->src_port };
    MoolahValue pps_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->pps };
    MoolahValue tick_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->tick_ms };
    MoolahValue dashboard_default = { .kind = MOOLAH_VALUE_BOOL, .b = out->stat_dashboard ? MOOLAH_TRUE : MOOLAH_FALSE };
    MoolahValue stat_interval_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->stat_update_interval_ms };
    MoolahValue batch_default = { .kind = MOOLAH_VALUE_LONG, .l = (long)out->tx_batch_pkts };
    MoolahValue drop_source_port_default = { .kind = MOOLAH_VALUE_BOOL, .b = out->drop_source_port ? MOOLAH_TRUE : MOOLAH_FALSE };
    MoolahValue no_drop_source_port_default = { .kind = MOOLAH_VALUE_BOOL, .b = MOOLAH_FALSE };

    MoolahCliAddMutexGroup(parser, "script-source", 0);
    MoolahCliAddMutexGroup(parser, "module-source", 0);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_STR, "script", "--script", NULL, "Load one Lua script file", 0, NULL, NULL, "script-source");
    MoolahCliAdd(parser, MOOLAHCLI_OPT_STR, "script-dir", "--script-dir", NULL, "Directory containing Lua scripts (disabled by default)", 0, NULL, &script_dir_default, "script-source");
    MoolahCliAdd(parser, MOOLAHCLI_OPT_STR, "test-script", "--test-script", NULL, "Load and validate one Lua script without starting the scanner", 0, NULL, NULL, "script-source");
    MoolahCliAdd(parser, MOOLAHCLI_OPT_STR, "module", "--module", NULL, "Load one native module by name or path", 0, NULL, NULL, "module-source");
    MoolahCliAdd(parser, MOOLAHCLI_OPT_STR, "modules-dir", "--modules-dir", NULL, "Load native modules from a directory (none by default)", 0, NULL, NULL, "module-source");
    MoolahCliAdd(parser, MOOLAHCLI_OPT_STR, "sclog-enable", "--sclog-enable", NULL, "Synblast log level: debug, info, warn, error, fatal, or off (default: off)", 0, NULL, &sclog_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_STR, "corelog-enable", "--corelog-enable", NULL, "Core log level: debug, info, sui, warn, error, fatal, or off (default: info)", 0, NULL, &corelog_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_STR, "log-file", "--log-file", NULL, "Append both loggers to this file (default: stdout)", 0, NULL, NULL, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_BOOL, "version", "--version", "-ver", "Print version and exit", 0, print_version_and_exit, NULL, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_BOOL, "sandboxed", "--sandboxed", NULL, "Restrict Lua standard libraries and dynamic code loading", 0, NULL, &sandboxed_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_BOOL, "enable-status", "--enable-status", NULL, "Show the live core status line", 0, NULL, &status_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_LONG, "max-coro", "--max-coro", NULL, "Maximum concurrent script actions (default: 256)", 0, NULL, &max_coro_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_LONG, "timeout", "--timeout", NULL, "Per-operation TCP timeout in milliseconds (default: 5000)", 0, NULL, &timeout_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_LONG, "lua-hotloop-threshold", "--lua-hotloop-threshold", NULL, "Loop iterations before LuaJIT records a hot loop (default: 56)", 0, NULL, &hotloop_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_STR, "cidr", "--cidr", "-c", "IPv4 CIDR range to scan", 0, NULL, &cidr_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_STR, "ports", "--ports", "-p", "Comma-separated destination ports", 0, NULL, &ports_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_LONG, "cooldown", "--cooldown", NULL, "Picker cooldown in milliseconds (default: 1000)", 0, NULL, &cooldown_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_LONG, "src-port", "--src-port", NULL, "Scanner source port (default: 49152)", 0, NULL, &src_port_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_LONG, "pps", "--pps", NULL, "SYN packet rate (default: 1000)", 0, NULL, &pps_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_LONG, "tick", "--tick", NULL, "Scanner tick interval in milliseconds (default: 20)", 0, NULL, &tick_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_BOOL, "dashboard", "--dashboard", NULL, "Enable the scanner stats dashboard", 0, NULL, &dashboard_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_BOOL, "drop-source-port", "--drop-source-port", NULL, "Drop inbound TCP packets to the scanner source port", 0, NULL, &drop_source_port_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_BOOL, "no-drop-source-port", "--no-drop-source-port", NULL, "Disable the source-port nftables filter", 0, NULL, &no_drop_source_port_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_LONG, "stat-interval", "--stat-interval", NULL, "Dashboard update interval in milliseconds (default: 250)", 0, NULL, &stat_interval_default, NULL);
    MoolahCliAdd(parser, MOOLAHCLI_OPT_LONG, "batch", "--batch", NULL, "Transmit batch size (default: 128)", 0, NULL, &batch_default, NULL);

    MoolahCliParse(parser, argc, argv);

    const char *cli_script = MoolahCliGetString(parser, "script");
    if (cli_script) out->script = cli_script;
    out->test_script = MoolahCliGetString(parser, "test-script");
    const char *cli_module = MoolahCliGetString(parser, "module");
    const char *cli_modules_dir = MoolahCliGetString(parser, "modules-dir");
    if (cli_module) {
        out->module = cli_module;
        out->modules_dir = NULL;
    } else if (cli_modules_dir) {
        out->modules_dir = cli_modules_dir;
        out->module = NULL;
    }
    out->script_dir = MoolahValueGetString(MoolahCliGet(parser, "script-dir"));
    out->sclog_level = MoolahValueGetString(MoolahCliGet(parser, "sclog-enable"));
    out->corelog_level = MoolahValueGetString(MoolahCliGet(parser, "corelog-enable"));
    const char *cli_log_file = MoolahCliGetString(parser, "log-file");
    if (cli_log_file) out->log_file = cli_log_file;
    out->sandboxed = MoolahValueGetBool(MoolahCliGet(parser, "sandboxed")) == MOOLAH_TRUE;
    out->enable_status = MoolahValueGetBool(MoolahCliGet(parser, "enable-status")) == MOOLAH_TRUE;
    if (!out->sclog_level ||
        (strcmp(out->sclog_level, "debug") && strcmp(out->sclog_level, "info") &&
         strcmp(out->sclog_level, "warn") && strcmp(out->sclog_level, "error") &&
         strcmp(out->sclog_level, "fatal") && strcmp(out->sclog_level, "off"))) {
        printf("invalid --sclog-enable level: %s (expected debug, info, warn, error, fatal, or off)",
                          out->sclog_level ? out->sclog_level : "(null)");
        return false;
    }
    if (!out->corelog_level ||
        (strcmp(out->corelog_level, "debug") && strcmp(out->corelog_level, "info") &&
         strcmp(out->corelog_level, "sui") &&
         strcmp(out->corelog_level, "warn") && strcmp(out->corelog_level, "error") &&
         strcmp(out->corelog_level, "fatal") && strcmp(out->corelog_level, "off"))) {
        printf("invalid --corelog-enable level: %s (expected debug, info, sui, warn, error, fatal, or off)",
                          out->corelog_level ? out->corelog_level : "(null)");
        return false;
    }
    out->max_coro = (uint32_t)MoolahValueGetLong(MoolahCliGet(parser, "max-coro"));
    out->op_timeout_ms = (unsigned)MoolahValueGetLong(MoolahCliGet(parser, "timeout"));
    long hotloop_value = MoolahValueGetLong(MoolahCliGet(parser, "lua-hotloop-threshold"));
    if (hotloop_value < 1 || hotloop_value > 1000000) {
        core_logger_error("invalid --lua-hotloop-threshold: %ld (expected 1-1000000)", hotloop_value);
        return false;
    }
    out->lua_hotloop_threshold = (uint32_t)hotloop_value;
    out->cidr = MoolahValueGetString(MoolahCliGet(parser, "cidr"));
    out->ports = MoolahValueGetString(MoolahCliGet(parser, "ports"));
    out->cooldown_ms = (uint32_t)MoolahValueGetLong(MoolahCliGet(parser, "cooldown"));
    out->src_port = (uint16_t)MoolahValueGetLong(MoolahCliGet(parser, "src-port"));
    out->pps = (uint32_t)MoolahValueGetLong(MoolahCliGet(parser, "pps"));
    out->tick_ms = (uint32_t)MoolahValueGetLong(MoolahCliGet(parser, "tick"));
    out->stat_dashboard = MoolahValueGetBool(MoolahCliGet(parser, "dashboard")) == MOOLAH_TRUE;
    out->stat_update_interval_ms = (uint32_t)MoolahValueGetLong(MoolahCliGet(parser, "stat-interval"));
    out->tx_batch_pkts = (uint32_t)MoolahValueGetLong(MoolahCliGet(parser, "batch"));
    out->drop_source_port = MoolahValueGetBool(MoolahCliGet(parser, "drop-source-port")) == MOOLAH_TRUE;
    if (MoolahValueGetBool(MoolahCliGet(parser, "no-drop-source-port")) == MOOLAH_TRUE)
        out->drop_source_port = 0;

    return true;
}

/* set only while the scan can be stopped */
static _Atomic(core_t *) console_core;

#ifdef _WIN32
static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type)
{
    core_logger_info("\nUser interrupted the session...with %lu\n", ctrl_type);
    if (ctrl_type != CTRL_C_EVENT && ctrl_type != CTRL_BREAK_EVENT)
        return FALSE;
    core_t *c = atomic_load(&console_core);
    if (c != NULL) core_stop_scan(c, (unsigned long)ctrl_type);
    return TRUE;
}
static void console_register(void) { SetConsoleCtrlHandler(console_ctrl_handler, TRUE); }
static void console_unregister(void) { atomic_store(&console_core, NULL); SetConsoleCtrlHandler(console_ctrl_handler, FALSE); }
#else
static void console_register(void) { }
static void console_unregister(void) { atomic_store(&console_core, NULL); }
#endif

static int cleanup(MoolahCli **parser, configuration_t *args,
                   core_t *core, int destroy_core,
                   int console_hook_registered, int summarize,
                   int exit_code)
{
    if (console_hook_registered)
        console_unregister();
    if (summarize && core)
        print_summary(core);
    if (destroy_core && core && !core_destroy(core) && exit_code == 0)
        exit_code = 1;
    if (parser && *parser) {
        MoolahCliDestroy(*parser);
        *parser = NULL;
    }
    clear_config(args);
    return exit_code;
}


int main(int argc, char **argv)
{
    version_t version = { 0, 1, 0};
    configuration_t config = {0};
    MoolahCli *parser = MoolahCliNew(argv[0], "Core scanner options", MOOLAHCLI_REMOVE_BUILTINS, argv);
    if (!parser)
    {
        printf("could not initialize command-line parser");
        return cleanup(&parser, &config, NULL, 0, 0, 0, 2);
    }

    if (!parse_config(argc, argv, "scan.conf", &config, parser, &version))
        return cleanup(&parser, &config, NULL, 0, 0, 0, 2);



    if (!config.log_file)
    {
        scan_logger_set_level_s(config.sclog_level);
        core_logger_init(core_log_level_from_string(config.corelog_level));
        core_logger_enable_colored_tags();
    }
    else
    {
        scan_logger_init_file(config.log_file, scan_logger_level_from_str(config.sclog_level));
        core_logger_init_file(config.log_file, core_log_level_from_string(config.corelog_level));
    }

    core_logger_debug("configuration loaded: scripts=%s modules=%s cidr=%s ports=%s",
                      config.script ? config.script : config.script_dir,
                      config.module ? config.module : (config.modules_dir ? config.modules_dir : "(none)"),
                      config.cidr, config.ports);

    core_t core = {0};
    core_logger_set_status_line_enabled(config.enable_status);

    if (config.test_script)
    {
#ifdef _WIN32
        core_logger_error("--test-script is currently supported only by the Linux core");
        return cleanup(&parser, &config, NULL, 0, 0, 0, 2);
#else
        int ok = core_test_script(&core, (char *)config.test_script);
        if (!ok)
        {
            core_logger_error("Lua script test failed: %s (%s)", core_error_name(core.last_error), core_error_to_string(core.last_error));
        }
        return cleanup(&parser, &config, NULL, 0, 0, 0, ok ? 0 : 1);
#endif
    }

    if (!core_init(&core, config.script ? config.script : config.script_dir, config.max_coro, config.op_timeout_ms, config.sandboxed, config.lua_hotloop_threshold))
    {
        core_logger_error("core initialization failed: %s (%s)", core_error_name(core.last_error), core_error_to_string(core.last_error));
        return cleanup(&parser, &config, &core, 1, 0, 1, 1);
    }

    if ((config.module && !core_load_module(&core, (char *)config.module)) || (config.modules_dir && !core_load_modules_dir(&core, config.modules_dir)))
    {
        core_logger_error("native module loading failed: %s (%s)", core_error_name(core.last_error), core_error_to_string(core.last_error));
        return cleanup(&parser, &config, &core, 1, 0, 0, 1);
    }

    if (!core_init_scanner(&core, config.cidr, config.ports, config.cooldown_ms, PICKER_FLAG_NONE, config.src_port, config.pps, config.tick_ms, config.stat_dashboard, config.stat_update_interval_ms, config.tx_batch_pkts, config.drop_source_port))
    {
        core_logger_error("scanner initialization failed: %s (%s)", core_error_name(core.last_error), core_error_to_string(core.last_error));
        return cleanup(&parser, &config, &core, 1, 0, 1, 1);
    }

    atomic_store(&console_core, &core);
    console_register();

    if (!core_start(&core))
    {
        core_logger_error("core start failed: %s (%s)", core_error_name(core.last_error), core_error_to_string(core.last_error));
        return cleanup(&parser, &config, &core, 1, 1, 1, 1);
    }

    core_run(&core);
    return cleanup(&parser, &config, &core, 1, 1, 1, 0);
}
