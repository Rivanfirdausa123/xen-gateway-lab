/*
 * schedlat - how late do timer wake-ups arrive?
 *
 * Sleeps until an absolute deadline over and over and records how far past
 * the deadline it woke up. In a Xen guest this includes the time the vCPU
 * spent waiting for a physical CPU, so it shows the hypervisor scheduler as
 * much as the guest kernel.
 *
 * If a wake-up is so late that whole periods went by, those periods are
 * skipped and show up as "lost" in the summary.
 */
#define _GNU_SOURCE
#include "stats.h"
#include "util.h"

#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

static void usage(void)
{
    fprintf(stderr,
        "usage: schedlat [-I INTERVAL_US] [-d SECONDS] [-p FIFO_PRIO] [-o CSV]\n"
        "  -I  timer interval (default: 1000)\n"
        "  -d  run time (default: 10)\n"
        "  -p  SCHED_FIFO priority, 0 keeps SCHED_OTHER (default: 0)\n"
        "  -o  write every sample to CSV\n");
    exit(EXIT_FAILURE);
}

int main(int argc, char **argv)
{
    long interval_us = 1000, seconds = 10, prio = 0;
    const char *csv = NULL;
    struct samples s;
    uint64_t interval_ns, next, end;
    int opt;

    while ((opt = getopt(argc, argv, "I:d:p:o:")) != -1) {
        switch (opt) {
        case 'I': interval_us = parse_long(optarg, 50, 1000000, "interval"); break;
        case 'd': seconds = parse_long(optarg, 1, 86400, "duration"); break;
        case 'p': prio = parse_long(optarg, 0, 99, "priority"); break;
        case 'o': csv = optarg; break;
        default: usage();
        }
    }

    if (prio > 0) {
        struct sched_param sp = { .sched_priority = (int)prio };

        if (sched_setscheduler(0, SCHED_FIFO, &sp) < 0)
            die("sched_setscheduler: %m");
    }
    if (mlockall(MCL_CURRENT | MCL_FUTURE) < 0)
        log_msg("mlockall failed, continuing without it");

    interval_ns = (uint64_t)interval_us * NSEC_PER_USEC;
    samples_init(&s, (size_t)(seconds * 1000000 / interval_us) + 1);

    next = now_ns() + interval_ns;
    end = next + (uint64_t)seconds * NSEC_PER_SEC;
    while (next < end) {
        uint64_t woke;

        sleep_until_ns(next);
        woke = now_ns();
        samples_add(&s, (double)(woke - next) / NSEC_PER_USEC);

        next += interval_ns;
        /* After a long stall, skip ahead instead of firing a burst. */
        while (next <= woke) {
            next += interval_ns;
            if (next <= woke)
                s.lost++;
        }
    }

    samples_print_summary(&s, stdout);
    if (csv && samples_write_csv(&s, csv, "latency_us") < 0)
        die("%s: %m", csv);
    samples_free(&s);
    return EXIT_SUCCESS;
}
