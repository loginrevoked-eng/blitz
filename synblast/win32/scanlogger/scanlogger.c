#include "scanlogger.h"

#include <stdlib.h>
#include <string.h>
#include <synchapi.h>
#include <time.h>
#include <windows.h>

static enum scan_logger_level current_level = SCAN_LOGGER_INFO;
static SRWLOCK log_lock = SRWLOCK_INIT;
static FILE *log_file;
static FILE *owned_log_file;
static int log_file_cleanup_registered;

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

enum scan_logger_level scan_logger_level_from_str(const char *level_name)
{
    if (!level_name) return (enum scan_logger_level)-1;
    if (strcmp(level_name, "debug") == 0) return SCAN_LOGGER_DEBUG;
    if (strcmp(level_name, "info") == 0) return SCAN_LOGGER_INFO;
    if (strcmp(level_name, "warn") == 0) return SCAN_LOGGER_WARN;
    if (strcmp(level_name, "error") == 0) return SCAN_LOGGER_ERROR;
    if (strcmp(level_name, "fatal") == 0) return SCAN_LOGGER_FATAL;
    if (strcmp(level_name, "off") == 0) return SCAN_LOGGER_OFF;
    return (enum scan_logger_level)-1;
}

int scan_logger_set_level_s(const char *level_name)
{
    enum scan_logger_level level = scan_logger_level_from_str(level_name);
    if ((int)level < 0 || level > SCAN_LOGGER_OFF) return 1;

    scan_logger_set_level(level);
    return 0;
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
    if (owned_log_file && owned_log_file != file) {
        fclose(owned_log_file);
        owned_log_file = NULL;
    }
    log_file = file;
    ReleaseSRWLockExclusive(&log_lock);
}

int scan_logger_output_is_terminal(void)
{
    AcquireSRWLockShared(&log_lock);
    FILE *stream = log_file != NULL ? log_file : stdout;
    int is_terminal = stream == stdout || stream == stderr;
    ReleaseSRWLockShared(&log_lock);
    return is_terminal;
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
    scan_logger_set_file(NULL);
    scan_logger_set_level(level);
}

static void scan_logger_close_owned_file(void)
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

int scan_logger_init_file(const char *file, enum scan_logger_level level)
{
    if (!file || !file[0]) return 1;
    FILE *stream = fopen(file, "a");
    if (!stream) return 1;
    if (!log_file_cleanup_registered) {
        if (atexit(scan_logger_close_owned_file) != 0) {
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
    ReleaseSRWLockExclusive(&log_lock);
    return 0;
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
