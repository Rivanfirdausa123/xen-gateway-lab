/*
 * loadgen - burn CPU and/or memory.
 *
 * Each CPU thread runs a tight arithmetic loop and counts how many rounds it
 * got through. That rate tells you how much CPU the domain really got.
 * The memory thread allocates a buffer and keeps touching every page.
 */
#define _GNU_SOURCE
#include "util.h"

#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PAGE_SIZE 4096
#define CHUNK_ITERATIONS 100000ULL

static atomic_bool stop_requested;
static atomic_ullong cpu_chunks;

static void on_signal(int sig)
{
    (void)sig;
    atomic_store(&stop_requested, true);
}

static void *cpu_worker(void *arg)
{
    uint64_t x = (uintptr_t)arg + 1;

    while (!atomic_load_explicit(&stop_requested, memory_order_relaxed)) {
        unsigned long long i;

        for (i = 0; i < CHUNK_ITERATIONS; i++)
            x = x * 6364136223846793005ULL + 1442695040888963407ULL;
        atomic_fetch_add_explicit(&cpu_chunks, 1, memory_order_relaxed);
    }
    /* Return x so the compiler can't throw the loop away. */
    return (void *)(uintptr_t)x;
}

static void *mem_worker(void *arg)
{
    size_t bytes = (size_t)(uintptr_t)arg << 20;
    unsigned char *buf = NULL;
    size_t allocated = 0;
    unsigned char pass = 0;

    /* Grow 16 MiB at a time so memory pressure builds up gradually. */
    while (allocated < bytes && !atomic_load(&stop_requested)) {
        size_t step = bytes - allocated < (16u << 20) ? bytes - allocated : (16u << 20);
        unsigned char *p = realloc(buf, allocated + step);

        if (!p) {
            log_msg("allocation stopped at %zu MiB", allocated >> 20);
            break;
        }
        buf = p;
        memset(buf + allocated, 0xa5, step);
        allocated += step;
    }
    log_msg("holding %zu MiB", allocated >> 20);

    while (!atomic_load(&stop_requested)) {
        size_t off;

        pass++;
        for (off = 0; off < allocated; off += PAGE_SIZE)
            buf[off] = pass;
    }
    free(buf);
    return NULL;
}

static void usage(void)
{
    fprintf(stderr,
        "usage: loadgen [-c THREADS] [-m MIB] [-t SECONDS] [-r REPORT_S]\n"
        "  -c  CPU worker threads (default: 1)\n"
        "  -m  memory to allocate and keep touching (default: 0)\n"
        "  -t  run time, 0 runs until killed (default: 0)\n"
        "  -r  print the iteration rate every REPORT_S seconds (default: 0)\n");
    exit(EXIT_FAILURE);
}

int main(int argc, char **argv)
{
    long threads = 1, mib = 0, seconds = 0, report_s = 0;
    pthread_t tids[64], mem_tid;
    uint64_t start, end, next_report;
    unsigned long long last_chunks = 0;
    double mops;
    int opt;
    long i;

    while ((opt = getopt(argc, argv, "c:m:t:r:")) != -1) {
        switch (opt) {
        case 'c': threads = parse_long(optarg, 0, 64, "threads"); break;
        case 'm': mib = parse_long(optarg, 0, 1 << 20, "memory"); break;
        case 't': seconds = parse_long(optarg, 0, 86400, "duration"); break;
        case 'r': report_s = parse_long(optarg, 0, 3600, "report interval"); break;
        default: usage();
        }
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    start = now_ns();
    for (i = 0; i < threads; i++)
        if (pthread_create(&tids[i], NULL, cpu_worker, (void *)(uintptr_t)i))
            die("pthread_create failed");
    if (mib > 0 && pthread_create(&mem_tid, NULL, mem_worker, (void *)(uintptr_t)mib))
        die("pthread_create failed");

    end = seconds ? start + (uint64_t)seconds * NSEC_PER_SEC : UINT64_MAX;
    next_report = report_s ? start + (uint64_t)report_s * NSEC_PER_SEC : UINT64_MAX;

    while (!atomic_load(&stop_requested)) {
        uint64_t now = now_ns();

        if (now >= end)
            break;
        if (now >= next_report) {
            unsigned long long chunks = atomic_load(&cpu_chunks);

            printf("t=%.1f mops=%.2f\n", (double)(now - start) / NSEC_PER_SEC,
                   (double)(chunks - last_chunks) * CHUNK_ITERATIONS / 1e6 / (double)report_s);
            fflush(stdout);
            last_chunks = chunks;
            next_report += (uint64_t)report_s * NSEC_PER_SEC;
        }
        usleep(10000);
    }
    atomic_store(&stop_requested, true);

    for (i = 0; i < threads; i++)
        pthread_join(tids[i], NULL);
    if (mib > 0)
        pthread_join(mem_tid, NULL);

    mops = (double)atomic_load(&cpu_chunks) * CHUNK_ITERATIONS / 1e6 /
           ((double)(now_ns() - start) / NSEC_PER_SEC);
    printf("threads=%ld seconds=%.1f mops=%.2f\n", threads,
           (double)(now_ns() - start) / NSEC_PER_SEC, mops);
    return EXIT_SUCCESS;
}
