#ifndef LAB_UTIL_H
#define LAB_UTIL_H

#include <netinet/in.h>
#include <stdint.h>

#define NSEC_PER_SEC  1000000000ULL
#define NSEC_PER_MSEC 1000000ULL
#define NSEC_PER_USEC 1000ULL

/* CLOCK_MONOTONIC in nanoseconds. */
uint64_t now_ns(void);

/* CLOCK_BOOTTIME in nanoseconds. Same clock as /proc/uptime. */
uint64_t boot_ns(void);

void sleep_until_ns(uint64_t deadline);

__attribute__((noreturn, format(printf, 1, 2)))
void die(const char *fmt, ...);

/* Print a log line to stderr, prefixed with uptime and program name. */
__attribute__((format(printf, 1, 2)))
void log_msg(const char *fmt, ...);

long parse_long(const char *s, long min, long max, const char *what);

/* Parse "a.b.c.d:port". Returns 0 on success, -1 otherwise. */
int parse_endpoint(const char *s, struct sockaddr_in *out);

/* Open a raw CAN socket bound to ifname. */
int can_open(const char *ifname);

/* Open a UDP socket on the given port. Port 0 picks a free one. */
int udp_open(uint16_t port);

#endif
