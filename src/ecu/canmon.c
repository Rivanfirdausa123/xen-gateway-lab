/*
 * canmon - show what's going on on a CAN bus.
 *
 * Once a second it prints the latest rpm, speed and coolant values plus how
 * many frames of each kind arrived. Think of it as a very plain instrument
 * cluster sitting behind the gateway.
 */
#define _GNU_SOURCE
#include "util.h"
#include "vehicle.h"

#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

struct dashboard {
    unsigned rpm;
    unsigned throttle;
    double speed_kmh;
    int coolant_c;
    unsigned long engine, speed, coolant, other;
};

static volatile sig_atomic_t stop_requested;

static void on_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

static void decode(struct dashboard *d, const struct can_frame *cf)
{
    switch (cf->can_id & CAN_SFF_MASK) {
    case CAN_ID_ENGINE:
        if (cf->len >= 3) {
            d->rpm = get_be16(cf->data);
            d->throttle = cf->data[2];
        }
        d->engine++;
        break;
    case CAN_ID_SPEED:
        if (cf->len >= 2)
            d->speed_kmh = get_be16(cf->data) / 100.0;
        d->speed++;
        break;
    case CAN_ID_COOLANT:
        if (cf->len >= 1)
            d->coolant_c = cf->data[0] - 40;
        d->coolant++;
        break;
    default:
        d->other++;
        break;
    }
}

static void print_line(struct dashboard *d, double elapsed_s)
{
    printf("%7.1fs  rpm=%-5u throttle=%3u%%  speed=%6.2f km/h  coolant=%3d C"
           "  | rx/s engine=%lu speed=%lu coolant=%lu other=%lu\n",
           elapsed_s, d->rpm, d->throttle, d->speed_kmh, d->coolant_c,
           d->engine, d->speed, d->coolant, d->other);
    fflush(stdout);
    d->engine = d->speed = d->coolant = d->other = 0;
}

int main(int argc, char **argv)
{
    const char *ifname = "vcan0";
    long seconds = 0;
    struct dashboard dash = { 0 };
    struct pollfd pfd;
    uint64_t start, next;
    int opt;

    while ((opt = getopt(argc, argv, "i:n:")) != -1) {
        switch (opt) {
        case 'i': ifname = optarg; break;
        case 'n': seconds = parse_long(optarg, 0, 86400, "seconds"); break;
        default:
            fprintf(stderr, "usage: canmon [-i IFACE] [-n SECONDS]\n");
            return EXIT_FAILURE;
        }
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    pfd.fd = can_open(ifname);
    pfd.events = POLLIN;
    start = now_ns();
    next = start + NSEC_PER_SEC;

    while (!stop_requested) {
        uint64_t now = now_ns();
        int timeout_ms = next > now ? (int)((next - now) / NSEC_PER_MSEC) : 0;

        if (poll(&pfd, 1, timeout_ms) > 0) {
            struct can_frame cf;

            if (read(pfd.fd, &cf, sizeof(cf)) == (ssize_t)sizeof(cf))
                decode(&dash, &cf);
        }

        now = now_ns();
        if (now >= next) {
            double elapsed = (double)(now - start) / NSEC_PER_SEC;

            print_line(&dash, elapsed);
            next += NSEC_PER_SEC;
            if (seconds && elapsed >= (double)seconds)
                break;
        }
    }

    close(pfd.fd);
    return EXIT_SUCCESS;
}
