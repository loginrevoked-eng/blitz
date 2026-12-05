#include "logger.h"

#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <synchapi.h>
#include <time.h>
#include <windows.h>

static enum core_logger_level current_level = CORE_LOGGER_INFO;
static SRWLOCK log_lock = SRWLOCK_INIT;
static FILE *log_file;
static atomic_uint last_line_was_status = ATOMIC_VAR_INIT(0);
static int colored_tags_enabled;

static const char *level_names[] = {
    "DEBUG",
    "INFO",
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
    log_file = file;
    ReleaseSRWLockExclusive(&log_lock);
}

void core_logger_show_stats(char *stats)
{
    AcquireSRWLockExclusive(&log_lock);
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
    unsigned status_was_last_line = atomic_exchange_explicit(&last_line_was_status, 0, memory_order_relaxed);
    if (status_was_last_line) {
        fputs("\r\x1b[2K", stdout);
        if (stream != stdout) fputc('\n', stdout);
    }
    if (include_stamp)
        fprintf(stream, "[%s] ", time_buf);
    if (include_level && colored_tags_enabled)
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
    core_logger_set_level(level);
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
