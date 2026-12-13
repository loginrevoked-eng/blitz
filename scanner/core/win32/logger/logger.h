#ifndef CORE_LOGGER_H
#define CORE_LOGGER_H

#include <stdarg.h>
#include <stdio.h>

#define CORE_ANSI_RESET   "\x1b[0m"
#define CORE_ANSI_BLACK   "\x1b[30m"
#define CORE_ANSI_RED     "\x1b[31m"
#define CORE_ANSI_GREEN   "\x1b[32m"
#define CORE_ANSI_YELLOW  "\x1b[33m"
#define CORE_ANSI_BLUE    "\x1b[34m"
#define CORE_ANSI_MAGENTA "\x1b[35m"
#define CORE_ANSI_CYAN    "\x1b[36m"
#define CORE_ANSI_WHITE   "\x1b[37m"
#define CORE_ANSI_BOLD    "\x1b[1m"

enum core_logger_level {
    CORE_LOGGER_DEBUG = 0,
    CORE_LOGGER_INFO,
    CORE_LOGGER_SUI,
    CORE_LOGGER_WARN,
    CORE_LOGGER_ERROR,
    CORE_LOGGER_FATAL,
    CORE_LOGGER_MANDATORY_INFO,
    CORE_LOGGER_OFF
};

void core_logger_set_level(enum core_logger_level level);
enum core_logger_level core_log_level_from_string(const char *level_name);
/* Sets a lowercase level name (debug/info/sui/warn/error/fatal/off).
 * Returns 0 on success and 1 for an unknown name. */
int core_logger_set_level_s(const char *level_name);
enum core_logger_level core_logger_get_level(void);
enum core_logger_level core_logger_set_off(void);
void core_logger_set_file(FILE *file);
void core_logger_set_status_line_enabled(int enabled);
/* Replaces the live stdout status line; pass NULL to clear it. */
void core_logger_show_stats(char *stats);
int core_logger_enable_ansi(void);
void core_logger_enable_colored_tags(void);
void core_logger_init(enum core_logger_level level);
int core_logger_init_file(const char *file, enum core_logger_level level);
void core_logger_debug(const char *fmt, ...);
void core_logger_log(const char *fmt, ...);
void core_logger_info(const char *fmt, ...);
void core_logger_sui(const char *fmt, ...);
void core_logger_info_m(int endl, const char *fmt, ...);
void core_logger_warn(const char *fmt, ...);
void core_logger_error(const char *fmt, ...);
void core_logger_fatal(const char *fmt, ...);
void core_logger_panic(int err, const char *fmt, ...);

#endif /* CORE_LOGGER_H */
