#include "logger.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <synchapi.h>
#include <time.h>
#include <windows.h>

static enum core_logger_level current_level = CORE_LOGGER_INFO;
static SRWLOCK log_lock = SRWLOCK_INIT;
static FILE *log_file;
static FILE *owned_log_file;
static int log_file_cleanup_registered;
static atomic_uint last_line_was_status = ATOMIC_VAR_INIT(0);
static int colored_tags_enabled;
static int status_line_enabled;

static const char *level_names[] = {
    "DEBUG",
    "INFO",
    "SUI",
    "WARN",
    "ERROR",
    "FATAL",
    "MANDATORY_INFO"
};

static const char *core_logger_level_color(enum core_logger_level level)
{
    switch (level) {
    case CORE_LOGGER_DEBUG: return CORE_ANSI_CYAN;
    case CORE_LOGGER_INFO: return CORE_ANSI_GREEN;
    case CORE_LOGGER_SUI: return CORE_ANSI_BOLD CORE_ANSI_GREEN;
    case CORE_LOGGER_WARN: return CORE_ANSI_YELLOW;
    case CORE_LOGGER_ERROR: return CORE_ANSI_RED;
    case CORE_LOGGER_FATAL: return CORE_ANSI_BOLD CORE_ANSI_RED;
    case CORE_LOGGER_MANDATORY_INFO: return CORE_ANSI_BLUE;
    case CORE_LOGGER_OFF: break;
    }
    return "";
}

enum core_logger_level core_logger_set_off(void)
{
    AcquireSRWLockExclusive(&log_lock);
    enum core_logger_level previous = current_level;
    current_level = CORE_LOGGER_OFF;
    ReleaseSRWLockExclusive(&log_lock);
    return previous;
}

void core_logger_set_level(enum core_logger_level level)
{
    AcquireSRWLockExclusive(&log_lock);
    current_level = level;
    ReleaseSRWLockExclusive(&log_lock);
}

enum core_logger_level core_log_level_from_string(const char *level_name)
{
    if (!level_name) return (enum core_logger_level)-1;
    if (strcmp(level_name, "debug") == 0) return CORE_LOGGER_DEBUG;
    if (strcmp(level_name, "info") == 0) return CORE_LOGGER_INFO;
    if (strcmp(level_name, "sui") == 0) return CORE_LOGGER_SUI;
    if (strcmp(level_name, "warn") == 0) return CORE_LOGGER_WARN;
    if (strcmp(level_name, "error") == 0) return CORE_LOGGER_ERROR;
    if (strcmp(level_name, "fatal") == 0) return CORE_LOGGER_FATAL;
    if (strcmp(level_name, "off") == 0) return CORE_LOGGER_OFF;
    return (enum core_logger_level)-1;
}

int core_logger_set_level_s(const char *level_name)
{
    enum core_logger_level level = core_log_level_from_string(level_name);
    if ((int)level < 0 || level > CORE_LOGGER_OFF) return 1;

    core_logger_set_level(level);
    return 0;
}

enum core_logger_level core_logger_get_level(void)
{
    AcquireSRWLockShared(&log_lock);
    enum core_logger_level level = current_level;
    ReleaseSRWLockShared(&log_lock);
    return level;
}

void core_logger_set_file(FILE *file)
{
    AcquireSRWLockExclusive(&log_lock);
    if (owned_log_file && owned_log_file != file) {
        fclose(owned_log_file);
        owned_log_file = NULL;
    }
    log_file = file;
    ReleaseSRWLockExclusive(&log_lock);
}

void core_logger_set_status_line_enabled(int enabled)
{
    AcquireSRWLockExclusive(&log_lock);
    status_line_enabled = enabled != 0;
    if (!status_line_enabled)
        atomic_store_explicit(&last_line_was_status, 0, memory_order_relaxed);
    ReleaseSRWLockExclusive(&log_lock);
}

void core_logger_show_stats(char *stats)
{
    AcquireSRWLockExclusive(&log_lock);
    if (!status_line_enabled ||
        (log_file != NULL && log_file != stdout && log_file != stderr)) {
        ReleaseSRWLockExclusive(&log_lock);
        return;
    }
    if(!last_line_was_status)fprintf(stdout, "\n");
    fprintf(stdout, "\r\x1b[2K%s", stats ? stats : "");
    fflush(stdout);
    atomic_store_explicit(&last_line_was_status, stats != NULL, memory_order_relaxed);
    ReleaseSRWLockExclusive(&log_lock);
}

static void core_logger_vwrite(enum core_logger_level level, const char *fmt, va_list args, int include_level, int endl, int include_stamp)
{
    AcquireSRWLockExclusive(&log_lock);
    if (level < current_level || level >= CORE_LOGGER_OFF) {
        ReleaseSRWLockExclusive(&log_lock);
        return;
    }

    time_t now = time(NULL);
    struct tm tm_info;
    localtime_s(&tm_info, &now);

    char time_buf[20];
    strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", &tm_info);

    FILE *stream = log_file != NULL ? log_file : stdout;
    unsigned status_was_last_line = status_line_enabled &&
        (stream == stdout || stream == stderr)
        ? atomic_exchange_explicit(&last_line_was_status, 0, memory_order_relaxed)
        : 0;
    if (status_was_last_line) {
        fputs("\r\x1b[2K", stdout);
        if (stream != stdout) fputc('\n', stdout);
    }
    if (include_stamp)
        fprintf(stream, "[%s] ", time_buf);
    if (include_level && colored_tags_enabled &&
        (stream == stdout || stream == stderr))
        fprintf(stream, "[%s%-5s%s] ", core_logger_level_color(level),
                level_names[level], CORE_ANSI_RESET);
    else if (include_level)
        fprintf(stream, "[%-5s] ", level_names[level]);
    vfprintf(stream, fmt, args);
    if (endl || (status_was_last_line && stream == stdout))
        fputc('\n', stream);
    fflush(stream);
    if (status_was_last_line && stream != stdout) fflush(stdout);
    ReleaseSRWLockExclusive(&log_lock);
}

int core_logger_enable_ansi(void)
{
    static const DWORD streams[] = { STD_OUTPUT_HANDLE, STD_ERROR_HANDLE };
    int enabled = 0;

    for (size_t i = 0; i < sizeof(streams) / sizeof(streams[0]); ++i) {
        HANDLE handle = GetStdHandle(streams[i]);
        DWORD mode;
        if (handle != NULL && handle != INVALID_HANDLE_VALUE &&
            GetConsoleMode(handle, &mode) &&
            SetConsoleMode(handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING))
            enabled = 1;
    }

    return enabled;
}

void core_logger_enable_colored_tags(void)
{
    core_logger_enable_ansi();
    AcquireSRWLockExclusive(&log_lock);
    colored_tags_enabled = 1;
    ReleaseSRWLockExclusive(&log_lock);
}

void core_logger_init(enum core_logger_level level)
{
    core_logger_enable_ansi();
    core_logger_set_file(NULL);
    core_logger_set_level(level);
}

static void core_logger_close_owned_file(void)
{
    AcquireSRWLockExclusive(&log_lock);
    if (owned_log_file) {
        if (log_file == owned_log_file) log_file = NULL;
        fflush(owned_log_file);
        fclose(owned_log_file);
        owned_log_file = NULL;
    }
    ReleaseSRWLockExclusive(&log_lock);
}

int core_logger_init_file(const char *file, enum core_logger_level level)
{
    if (!file || !file[0]) return 1;
    FILE *stream = fopen(file, "a");
    if (!stream) return 1;
    if (!log_file_cleanup_registered) {
        if (atexit(core_logger_close_owned_file) != 0) {
            fclose(stream);
            return 1;
        }
        log_file_cleanup_registered = 1;
    }
    AcquireSRWLockExclusive(&log_lock);
    if (owned_log_file) fclose(owned_log_file);
    owned_log_file = stream;
    log_file = stream;
    current_level = level;
    atomic_store_explicit(&last_line_was_status, 0, memory_order_relaxed);
    ReleaseSRWLockExclusive(&log_lock);
    return 0;
}

void core_logger_debug(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    core_logger_vwrite(CORE_LOGGER_DEBUG, fmt, args, 1, 1, 1);
    va_end(args);
}

void core_logger_log(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    core_logger_vwrite(CORE_LOGGER_INFO, fmt, args, 0, 0, 0);
    va_end(args);
}

void core_logger_info(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    core_logger_vwrite(CORE_LOGGER_INFO, fmt, args, 1, 1, 1);
    va_end(args);
}

void core_logger_sui(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    core_logger_vwrite(CORE_LOGGER_SUI, fmt, args, 1, 1, 1);
    va_end(args);
}

void core_logger_info_m(int endl, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    core_logger_vwrite(CORE_LOGGER_MANDATORY_INFO, fmt, args, 0, endl, 0);
    va_end(args);
}

void core_logger_warn(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    core_logger_vwrite(CORE_LOGGER_WARN, fmt, args, 1, 1, 1);
    va_end(args);
}

void core_logger_error(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    core_logger_vwrite(CORE_LOGGER_ERROR, fmt, args, 1, 1, 1);
    va_end(args);
}

void core_logger_fatal(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    core_logger_vwrite(CORE_LOGGER_FATAL, fmt, args, 1, 1, 1);
    va_end(args);
}

void core_logger_panic(int err, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    core_logger_vwrite(CORE_LOGGER_FATAL, fmt, args, 1, 1, 1);
    va_end(args);
    exit(err);
}
