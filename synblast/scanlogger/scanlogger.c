#include "scanlogger.h"

#include <stdlib.h>
#include <synchapi.h>
#include <time.h>
#include <windows.h>

static enum scan_logger_level current_level = SCAN_LOGGER_INFO;
static SRWLOCK log_lock = SRWLOCK_INIT;
static FILE *log_file;

static const char *level_names[] = {
    "DEBUG",
    "INFO",
    "WARN",
    "ERROR",
    "FATAL",
    "MANDATORY_INFO"
};

enum scan_logger_level scan_logger_set_off(void)
{
    AcquireSRWLockExclusive(&log_lock);
    enum scan_logger_level previous = current_level;
    current_level = SCAN_LOGGER_OFF;
    ReleaseSRWLockExclusive(&log_lock);
    return previous;
}

void scan_logger_set_level(enum scan_logger_level level)
{
    AcquireSRWLockExclusive(&log_lock);
    current_level = level;
    ReleaseSRWLockExclusive(&log_lock);
}

enum scan_logger_level scan_logger_get_level(void)
{
    AcquireSRWLockShared(&log_lock);
    enum scan_logger_level level = current_level;
    ReleaseSRWLockShared(&log_lock);
    return level;
}

void scan_logger_set_file(FILE *file)
{
    AcquireSRWLockExclusive(&log_lock);
    log_file = file;
    ReleaseSRWLockExclusive(&log_lock);
}

static void scan_logger_vwrite(enum scan_logger_level level, const char *fmt,
                               va_list args, int include_level, int endl,
                               int include_stamp)
{
    AcquireSRWLockExclusive(&log_lock);
    if (level < current_level || level >= SCAN_LOGGER_OFF) {
        ReleaseSRWLockExclusive(&log_lock);
        return;
    }

    time_t now = time(NULL);
    struct tm tm_info;
    localtime_s(&tm_info, &now);

    char time_buf[20];
    strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", &tm_info);

    FILE *stream = log_file != NULL ? log_file : stdout;
    if (include_stamp)
        fprintf(stream, "[%s] ", time_buf);
    if (include_level)
        fprintf(stream, "[%-5s] ", level_names[level]);
    vfprintf(stream, fmt, args);
    if (endl)
        fputc('\n', stream);
    fflush(stream);
    ReleaseSRWLockExclusive(&log_lock);
}

int scan_logger_enable_ansi(void)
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

void scan_logger_init(enum scan_logger_level level)
{
    scan_logger_enable_ansi();
    scan_logger_set_level(level);
}

void scan_logger_debug(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    scan_logger_vwrite(SCAN_LOGGER_DEBUG, fmt, args, 1, 1, 1);
    va_end(args);
}

void scan_logger_log(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    scan_logger_vwrite(SCAN_LOGGER_INFO, fmt, args, 0, 0, 0);
    va_end(args);
}

void scan_logger_info(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    scan_logger_vwrite(SCAN_LOGGER_INFO, fmt, args, 1, 1, 1);
    va_end(args);
}

void scan_logger_info_m(int endl, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    scan_logger_vwrite(SCAN_LOGGER_MANDATORY_INFO, fmt, args, 0, endl, 0);
    va_end(args);
}

void scan_logger_warn(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    scan_logger_vwrite(SCAN_LOGGER_WARN, fmt, args, 1, 1, 1);
    va_end(args);
}

void scan_logger_error(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    scan_logger_vwrite(SCAN_LOGGER_ERROR, fmt, args, 1, 1, 1);
    va_end(args);
}

void scan_logger_fatal(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    scan_logger_vwrite(SCAN_LOGGER_FATAL, fmt, args, 1, 1, 1);
    va_end(args);
}

void scan_logger_panic(int err, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    scan_logger_vwrite(SCAN_LOGGER_FATAL, fmt, args, 1, 1, 1);
    va_end(args);
    exit(err);
}
