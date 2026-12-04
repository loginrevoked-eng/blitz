#ifndef LOGGING_H
#define LOGGING_H

#include <stdarg.h>
#include <stdio.h>

#define ANSI_RESET   "\x1b[0m"
#define ANSI_BLACK   "\x1b[30m"
#define ANSI_RED     "\x1b[31m"
#define ANSI_GREEN   "\x1b[32m"
#define ANSI_YELLOW  "\x1b[33m"
#define ANSI_BLUE    "\x1b[34m"
#define ANSI_MAGENTA "\x1b[35m"
#define ANSI_CYAN    "\x1b[36m"
#define ANSI_WHITE   "\x1b[37m"
#define ANSI_BOLD    "\x1b[1m"

enum log_level {
    LOG_DEBUG = 0,
    LOG_INFO,
    LOG_WARN,
    LOG_ERROR,
    LOG_FATAL,
    LOG_MANDATORY_INFO,
    LOG_OFF
};


#define log log_msg
void log_set_level(enum log_level level);
enum log_level log_get_level(void);
enum log_level log_set_off(void);
void logging_set_file(FILE *file);
int enable_ansi(void);
void logger_init(enum log_level lv);
void debug(const char *fmt, ...);
void log_msg(const char *fmt, ...);
void info(const char *fmt, ...);
void info_m(int endl, const char *fmt, ...);
void warn(const char *fmt, ...);
void error(const char *fmt, ...);
void fatal(const char *fmt, ...);
void panic(int err, const char *fmt, ...);
#endif // LOGGING_H
