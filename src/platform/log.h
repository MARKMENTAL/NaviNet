#ifndef NAVINET_PLATFORM_LOG_H
#define NAVINET_PLATFORM_LOG_H

void log_info(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void log_error(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
