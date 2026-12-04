#include "logging.h"
#include <stdio.h>
#include <synchapi.h>
#include <time.h>
#include <stdlib.h>
#include <windows.h>


static enum log_level current_level = LOG_INFO;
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

enum log_level log_set_off(void)
{
    AcquireSRWLockExclusive(&log_lock);
    enum log_level p = current_level;
    current_level = LOG_OFF;
    ReleaseSRWLockExclusive(&log_lock);
    return p;
}

void log_set_level(enum log_level level) {
    AcquireSRWLockExclusive(&log_lock);
    current_level = level;
    ReleaseSRWLockExclusive(&log_lock);
}

enum log_level log_get_level(void) {
    AcquireSRWLockShared(&log_lock);
    enum log_level level = current_level;
    ReleaseSRWLockShared(&log_lock);
    return level;
}

void logging_set_file(FILE *file)
{
    AcquireSRWLockExclusive(&log_lock);
    log_file = file;
    ReleaseSRWLockExclusive(&log_lock);
}

static void __log(enum log_level level, const char *fmt, va_list args, int include_level, int endl, int include_stamp)
{
    AcquireSRWLockExclusive(&log_lock);
    if (level < current_level || level >= LOG_OFF) {
        ReleaseSRWLockExclusive(&log_lock);
        return;
    }

    time_t now = time(NULL);
    struct tm tm_info;
    localtime_s(&tm_info, &now);

    char time_buf[20];
    strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", &tm_info);

    FILE *stream = log_file != NULL ? log_file : stdout;

    if(include_stamp) fprintf(stream, "[%s] ", time_buf);
    if (include_level) {
        fprintf(stream, "[%-5s] ", level_names[level]);
    }
    vfprintf(stream, fmt, args);
    if(endl) fprintf(stream, "\n");
    fflush(stream);
    ReleaseSRWLockExclusive(&log_lock);
}

int enable_ansi(void)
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

void logger_init(enum log_level lv)
{
    enable_ansi();
    log_set_level(lv);
    //InitializeSRWLock(&log_lock);
}

void debug(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    __log(LOG_DEBUG, fmt, args, 1, 1, 1);
    va_end(args);
}

void log_msg(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    __log(LOG_INFO, fmt, args, 0, 0, 0);
    va_end(args);
}

void info(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    __log(LOG_INFO, fmt, args, 1, 1, 1);
    va_end(args);
}

void info_m(int endl, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    __log(LOG_MANDATORY_INFO, fmt, args, 0, endl, 0);
    va_end(args);
}

void warn(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    __log(LOG_WARN, fmt, args, 1, 1, 1);
    va_end(args);
}

void error(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    __log(LOG_ERROR, fmt, args, 1, 1, 1);
    va_end(args);
}

void fatal(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    __log(LOG_FATAL, fmt, args, 1, 1, 1);
    va_end(args);
}


void panic(int err, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    __log(LOG_FATAL, fmt, args, 1, 1, 1);
    va_end(args);
    exit(err);
}
