#ifndef SCANLOGGER_H
#define SCANLOGGER_H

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

enum scan_logger_level {
    SCAN_LOGGER_DEBUG = 0,
    SCAN_LOGGER_INFO,
    SCAN_LOGGER_WARN,
    SCAN_LOGGER_ERROR,
    SCAN_LOGGER_FATAL,
    SCAN_LOGGER_MANDATORY_INFO,
    SCAN_LOGGER_OFF
};

void scan_logger_set_level(enum scan_logger_level level);
enum scan_logger_level scan_logger_level_from_str(const char *level_name);
/* Sets a lowercase level name (debug/info/warn/error/fatal/off).
 * Returns 0 on success and 1 for an unknown name. */
int scan_logger_set_level_s(const char *level_name);
enum scan_logger_level scan_logger_get_level(void);
enum scan_logger_level scan_logger_set_off(void);
void scan_logger_set_file(FILE *file);
int scan_logger_output_is_terminal(void);
int scan_logger_enable_ansi(void);
void scan_logger_init(enum scan_logger_level level);
int scan_logger_init_file(const char *file, enum scan_logger_level level);
void scan_logger_debug(const char *fmt, ...);
void scan_logger_log(const char *fmt, ...);
void scan_logger_info(const char *fmt, ...);
void scan_logger_info_m(int endl, const char *fmt, ...);
void scan_logger_warn(const char *fmt, ...);
void scan_logger_error(const char *fmt, ...);
void scan_logger_fatal(const char *fmt, ...);
void scan_logger_panic(int err, const char *fmt, ...);

#endif /* SCANLOGGER_H */
