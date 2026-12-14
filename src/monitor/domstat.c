/*
 * domstat - log CPU and memory use of every domain, using libxenstat.
 *
 * Output is CSV: time_s,domid,name,vcpus,cpu_pct,mem_mib. time_s comes from
 * the same clock as /proc/uptime, so it lines up with timestamps taken in
 * shell scripts. cpu_pct is per physical CPU: two busy vCPUs show as 200.
 *
 * -f just prints the free host memory in KiB. `xl info` only gives MiB,
 * which is too coarse for the memory overhead test.
 */
#define _GNU_SOURCE
#include "util.h"

#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xenstat.h>

#define MAX_DOMID 32768

static volatile sig_atomic_t stop_requested;

static void on_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

static void usage(void)
{
    fprintf(stderr,
        "usage: domstat [-i INTERVAL_MS] [-n SAMPLES] [-o CSV]\n"
        "       domstat -f\n"
        "  -i  sampling interval (default: 1000)\n"
        "  -n  stop after SAMPLES rows per domain, 0 runs until killed (default: 0)\n"
        "  -o  output file (default: stdout)\n"
        "  -f  print free host memory in KiB and exit\n");
    exit(EXIT_FAILURE);
}

static int print_free_memory(xenstat_handle *xh)
{
    xenstat_node *node = xenstat_get_node(xh, 0);

    if (!node)
        die("xenstat_get_node failed");
    printf("%llu\n", xenstat_node_free_mem(node) >> 10);
    xenstat_free_node(node);
    xenstat_uninit(xh);
    return EXIT_SUCCESS;
}

int main(int argc, char **argv)
{
    static unsigned long long prev_cpu[MAX_DOMID];
    static unsigned char seen[MAX_DOMID];
    long interval_ms = 1000, limit = 0, taken = 0;
    const char *path = NULL;
    bool free_only = false;
    xenstat_handle *xh;
    FILE *out = stdout;
    uint64_t prev_t = 0, next;
    int opt;

    while ((opt = getopt(argc, argv, "i:n:o:f")) != -1) {
        switch (opt) {
        case 'i': interval_ms = parse_long(optarg, 10, 3600000, "interval"); break;
        case 'n': limit = parse_long(optarg, 0, 100000000, "samples"); break;
        case 'o': path = optarg; break;
        case 'f': free_only = true; break;
        default: usage();
        }
    }

    xh = xenstat_init();
    if (!xh)
        die("xenstat_init failed (is this Dom0?)");

    if (free_only)
        return print_free_memory(xh);

    if (path && !(out = fopen(path, "w")))
        die("%s: %m", path);

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    setvbuf(out, NULL, _IOLBF, 0);
    fprintf(out, "time_s,domid,name,vcpus,cpu_pct,mem_mib\n");

    next = now_ns();
    while (!stop_requested && (!limit || taken <= limit)) {
        xenstat_node *node = xenstat_get_node(xh, XENSTAT_ALL);
        uint64_t t = boot_ns();
        unsigned i, ndom;

        if (!node)
            die("xenstat_get_node failed");

        ndom = xenstat_node_num_domains(node);
        for (i = 0; i < ndom; i++) {
            xenstat_domain *d = xenstat_node_domain_by_index(node, i);
            unsigned id = xenstat_domain_id(d);
            unsigned long long cpu = xenstat_domain_cpu_ns(d);

            if (id >= MAX_DOMID)
                continue;
            /* Nothing to compare against on the first sample. */
            if (seen[id] && prev_t && cpu >= prev_cpu[id]) {
                double pct = 100.0 * (double)(cpu - prev_cpu[id]) / (double)(t - prev_t);

                fprintf(out, "%.3f,%u,%s,%u,%.2f,%.1f\n",
                        (double)t / NSEC_PER_SEC, id, xenstat_domain_name(d),
                        xenstat_domain_num_vcpus(d), pct,
                        (double)xenstat_domain_cur_mem(d) / (1 << 20));
            }
            prev_cpu[id] = cpu;
            seen[id] = 1;
        }
        xenstat_free_node(node);
        prev_t = t;
        taken++;

        next += (uint64_t)interval_ms * NSEC_PER_MSEC;
        sleep_until_ns(next);
    }

    xenstat_uninit(xh);
    if (out != stdout)
        fclose(out);
    return EXIT_SUCCESS;
}
