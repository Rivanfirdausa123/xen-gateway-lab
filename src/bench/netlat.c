/*
 * netlat - UDP round trip between domains.
 *
 *   netlat -s [-l PORT]                      echo server
 *   netlat -c ADDR:PORT [-n N] [-I US] ...   client
 */
#define _GNU_SOURCE
#include "stats.h"
#include "util.h"

#include <arpa/inet.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

struct probe {
    uint64_t seq;
    uint64_t t_send;
};

static void usage(void)
{
    fprintf(stderr,
        "usage: netlat -s [-l PORT]\n"
        "       netlat -c ADDR:PORT [-n COUNT] [-I INTERVAL_US] [-t TIMEOUT_MS] [-o CSV]\n");
    exit(EXIT_FAILURE);
}

static void serve(uint16_t port)
{
    int fd = udp_open(port);

    log_msg("echo server on udp/%u", port);
    for (;;) {
        char buf[2048];
        struct sockaddr_in src;
        socklen_t len = sizeof(src);
        ssize_t n = recvfrom(fd, buf, sizeof(buf), 0, (struct sockaddr *)&src, &len);

        if (n > 0)
            sendto(fd, buf, (size_t)n, 0, (struct sockaddr *)&src, len);
    }
}

static int wait_reply(int fd, uint64_t seq, uint64_t deadline)
{
    struct pollfd pfd = { .fd = fd, .events = POLLIN };

    for (;;) {
        struct probe p;
        uint64_t now = now_ns();

        if (now >= deadline)
            return -1;
        if (poll(&pfd, 1, (int)((deadline - now) / NSEC_PER_MSEC) + 1) <= 0)
            continue;
        if (recv(fd, &p, sizeof(p), 0) == (ssize_t)sizeof(p) && p.seq == seq)
            return 0;
    }
}

static void measure(const struct sockaddr_in *peer, long count, long interval_us,
                    long timeout_ms, const char *csv)
{
    struct samples s;
    uint64_t next;
    long i;
    int fd = udp_open(0);

    if (connect(fd, (const struct sockaddr *)peer, sizeof(*peer)) < 0)
        die("connect: %m");

    samples_init(&s, (size_t)count);
    next = now_ns();
    for (i = 0; i < count; i++) {
        struct probe p = { .seq = (uint64_t)i };

        sleep_until_ns(next);
        next += (uint64_t)interval_us * NSEC_PER_USEC;

        p.t_send = now_ns();
        if (send(fd, &p, sizeof(p), 0) != (ssize_t)sizeof(p)) {
            s.lost++;
            continue;
        }
        if (wait_reply(fd, p.seq, p.t_send + (uint64_t)timeout_ms * NSEC_PER_MSEC) == 0)
            samples_add(&s, (double)(now_ns() - p.t_send) / NSEC_PER_USEC);
        else
            s.lost++;
    }

    samples_print_summary(&s, stdout);
    if (csv && samples_write_csv(&s, csv, "rtt_us") < 0)
        die("%s: %m", csv);
    samples_free(&s);
    close(fd);
}

int main(int argc, char **argv)
{
    struct sockaddr_in peer;
    bool server = false, have_peer = false;
    long port = 7100, count = 1000, interval_us = 1000, timeout_ms = 100;
    const char *csv = NULL;
    int opt;

    while ((opt = getopt(argc, argv, "sl:c:n:I:t:o:")) != -1) {
        switch (opt) {
        case 's': server = true; break;
        case 'l': port = parse_long(optarg, 1, 65535, "port"); break;
        case 'c':
            if (parse_endpoint(optarg, &peer) < 0)
                die("invalid address '%s'", optarg);
            have_peer = true;
            break;
        case 'n': count = parse_long(optarg, 1, 10000000, "count"); break;
        case 'I': interval_us = parse_long(optarg, 0, 10000000, "interval"); break;
        case 't': timeout_ms = parse_long(optarg, 1, 60000, "timeout"); break;
        case 'o': csv = optarg; break;
        default: usage();
        }
    }

    if (server)
        serve((uint16_t)port);
    else if (have_peer)
        measure(&peer, count, interval_us, timeout_ms, csv);
    else
        usage();
    return EXIT_SUCCESS;
}
