/*
 * ecusim - a fake engine control unit.
 *
 * Sends engine, speed and coolant frames at fixed rates. It also answers
 * diagnostic requests (0x7DF) by echoing the payload back as 0x7E8, which is
 * how canlat measures the round trip through the gateway.
 *
 * --flood turns it into a broken node that writes frames as fast as it can,
 * using the engine ID unless --id says otherwise. The fault isolation test
 * uses this.
 */
#define _GNU_SOURCE
#include "util.h"
#include "vehicle.h"

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct periodic {
    canid_t id;
    uint64_t period_ns;
    uint64_t next_ns;
    void (*fill)(struct can_frame *cf, double t);
};

static volatile sig_atomic_t stop_requested;

static void on_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

static void fill_engine(struct can_frame *cf, double t)
{
    double rpm = 2200.0 + 1400.0 * sin(t * 0.4);
    double throttle = 35.0 + 30.0 * sin(t * 0.4 + 0.3);

    cf->len = 3;
    put_be16(cf->data, (uint16_t)rpm);
    cf->data[2] = (uint8_t)throttle;
}

static void fill_speed(struct can_frame *cf, double t)
{
    double kmh = 60.0 + 45.0 * sin(t * 0.1);

    cf->len = 2;
    put_be16(cf->data, (uint16_t)(kmh * 100.0));
}

static void fill_coolant(struct can_frame *cf, double t)
{
    double celsius = 88.0 + 4.0 * sin(t * 0.02);

    cf->len = 1;
    cf->data[0] = (uint8_t)(celsius + 40.0);
}

static void send_frame(int fd, const struct can_frame *cf)
{
    if (write(fd, cf, sizeof(*cf)) < 0 &&
        errno != ENOBUFS && errno != EAGAIN)
        die("write: %m");
}

static void answer_diagnostics(int fd)
{
    struct can_frame req, resp;

    while (read(fd, &req, sizeof(req)) == (ssize_t)sizeof(req)) {
        if ((req.can_id & CAN_SFF_MASK) != CAN_ID_DIAG_REQ)
            continue;
        resp = req;
        resp.can_id = CAN_ID_DIAG_RESP;
        send_frame(fd, &resp);
    }
}

static void run_schedule(int fd)
{
    struct periodic sched[] = {
        { CAN_ID_ENGINE,  10 * NSEC_PER_MSEC,  0, fill_engine },
        { CAN_ID_SPEED,   20 * NSEC_PER_MSEC,  0, fill_speed },
        { CAN_ID_COOLANT, 100 * NSEC_PER_MSEC, 0, fill_coolant },
    };
    const size_t count = sizeof(sched) / sizeof(sched[0]);
    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    uint64_t start = now_ns();
    size_t i;

    for (i = 0; i < count; i++)
        sched[i].next_ns = start;

    while (!stop_requested) {
        uint64_t now = now_ns();
        uint64_t next = UINT64_MAX;
        int timeout_ms;

        for (i = 0; i < count; i++) {
            if (now >= sched[i].next_ns) {
                struct can_frame cf = { .can_id = sched[i].id };

                sched[i].fill(&cf, (double)(now - start) / NSEC_PER_SEC);
                send_frame(fd, &cf);
                sched[i].next_ns += sched[i].period_ns;
                if (sched[i].next_ns < now)
                    sched[i].next_ns = now + sched[i].period_ns;
            }
            if (sched[i].next_ns < next)
                next = sched[i].next_ns;
        }

        now = now_ns();
        timeout_ms = next > now ? (int)((next - now + NSEC_PER_MSEC - 1) / NSEC_PER_MSEC) : 0;
        if (poll(&pfd, 1, timeout_ms) > 0)
            answer_diagnostics(fd);
    }
}

static void run_flood(int fd, canid_t id)
{
    struct can_frame cf = { .can_id = id };
    uint64_t sent = 0;
    uint64_t start = now_ns();

    fill_engine(&cf, 0);
    while (!stop_requested) {
        send_frame(fd, &cf);
        sent++;
        if ((sent & 0xff) == 0)
            answer_diagnostics(fd);
    }
    log_msg("flood sent %llu frames (%.0f frames/s)", (unsigned long long)sent,
            (double)sent * NSEC_PER_SEC / (double)(now_ns() - start));
}

static void usage(void)
{
    fprintf(stderr,
        "usage: ecusim [-i IFACE] [--flood [--id ID]]\n"
        "  -i, --can IFACE  CAN interface (default: vcan0)\n"
        "  -f, --flood      send frames without pacing\n"
        "  -I, --id ID      CAN ID used in flood mode (default: 0x100)\n");
    exit(EXIT_FAILURE);
}

int main(int argc, char **argv)
{
    static const struct option longopts[] = {
        { "can",   required_argument, NULL, 'i' },
        { "flood", no_argument,       NULL, 'f' },
        { "id",    required_argument, NULL, 'I' },
        { NULL, 0, NULL, 0 },
    };
    const char *ifname = "vcan0";
    canid_t flood_id = CAN_ID_ENGINE;
    bool flood = false;
    int fd, opt;

    while ((opt = getopt_long(argc, argv, "i:fI:", longopts, NULL)) != -1) {
        switch (opt) {
        case 'i': ifname = optarg; break;
        case 'f': flood = true; break;
        case 'I': flood_id = (canid_t)parse_long(optarg, 0, CAN_SFF_MASK, "CAN ID"); break;
        default: usage();
        }
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    fd = can_open(ifname);
    /* We only peek at incoming requests between sends, so don't block. */
    if (fcntl(fd, F_SETFL, O_NONBLOCK) < 0)
        die("fcntl: %m");

    if (flood)
        run_flood(fd, flood_id);
    else
        run_schedule(fd);

    close(fd);
    return EXIT_SUCCESS;
}
