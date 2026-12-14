/*
 * canlat - measure CAN round trip time through the gateway.
 *
 * Puts a diagnostic request (0x7DF) with a sequence number on the local bus
 * and waits for the ECU in the guest to answer with 0x7E8. The frame passes
 * through both gateways and the virtual Ethernet link on the way.
 */
#define _GNU_SOURCE
#include "stats.h"
#include "util.h"
#include "vehicle.h"

#include <linux/can/raw.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

static void usage(void)
{
    fprintf(stderr,
        "usage: canlat [-i IFACE] [-n COUNT] [-I INTERVAL_US] [-t TIMEOUT_MS] [-o CSV]\n");
    exit(EXIT_FAILURE);
}

/* Wait for the reply to seq. Returns -1 if it doesn't come in time. */
static int wait_response(int fd, uint32_t seq, uint64_t deadline)
{
    struct pollfd pfd = { .fd = fd, .events = POLLIN };

    for (;;) {
        struct can_frame cf;
        uint64_t now = now_ns();
        int timeout_ms;

        if (now >= deadline)
            return -1;
        timeout_ms = (int)((deadline - now + NSEC_PER_MSEC - 1) / NSEC_PER_MSEC);
        if (poll(&pfd, 1, timeout_ms) <= 0)
            continue;
        if (read(fd, &cf, sizeof(cf)) != (ssize_t)sizeof(cf))
            continue;
        if (cf.len >= 4 && get_be32(cf.data) == seq)
            return 0;
    }
}

int main(int argc, char **argv)
{
    const char *ifname = "vcan0";
    const char *csv = NULL;
    long count = 1000, interval_us = 1000, timeout_ms = 100;
    struct can_filter filter = { .can_id = CAN_ID_DIAG_RESP, .can_mask = CAN_SFF_MASK };
    struct samples s;
    uint64_t next;
    int fd, opt;
    long i;

    while ((opt = getopt(argc, argv, "i:n:I:t:o:")) != -1) {
        switch (opt) {
        case 'i': ifname = optarg; break;
        case 'n': count = parse_long(optarg, 1, 10000000, "count"); break;
        case 'I': interval_us = parse_long(optarg, 0, 10000000, "interval"); break;
        case 't': timeout_ms = parse_long(optarg, 1, 60000, "timeout"); break;
        case 'o': csv = optarg; break;
        default: usage();
        }
    }

    fd = can_open(ifname);
    if (setsockopt(fd, SOL_CAN_RAW, CAN_RAW_FILTER, &filter, sizeof(filter)) < 0)
        die("CAN_RAW_FILTER: %m");

    samples_init(&s, (size_t)count);
    next = now_ns();

    for (i = 0; i < count; i++) {
        struct can_frame req = { .can_id = CAN_ID_DIAG_REQ, .len = 8 };
        uint32_t seq = (uint32_t)i;
        uint64_t t0;

        sleep_until_ns(next);
        next += (uint64_t)interval_us * NSEC_PER_USEC;

        put_be32(req.data, seq);
        t0 = now_ns();
        if (write(fd, &req, sizeof(req)) != (ssize_t)sizeof(req))
            die("write: %m");

        if (wait_response(fd, seq, t0 + (uint64_t)timeout_ms * NSEC_PER_MSEC) == 0)
            samples_add(&s, (double)(now_ns() - t0) / NSEC_PER_USEC);
        else
            s.lost++;
    }

    samples_print_summary(&s, stdout);
    if (csv && samples_write_csv(&s, csv, "rtt_us") < 0)
        die("%s: %m", csv);
    samples_free(&s);
    close(fd);
    return EXIT_SUCCESS;
}
