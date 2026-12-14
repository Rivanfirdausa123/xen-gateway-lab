#ifndef LAB_STATS_H
#define LAB_STATS_H

#include <stddef.h>
#include <stdio.h>

/* Latency samples in microseconds. Grows as needed. */
struct samples {
    double *v;
    size_t n;
    size_t cap;
    size_t lost;
};

void samples_init(struct samples *s, size_t capacity);
void samples_free(struct samples *s);
void samples_add(struct samples *s, double us);

/*
 * Prints a single line like
 *   n=... lost=... min=... mean=... p50=... p90=... p99=... p999=... max=...
 * with everything in microseconds.
 */
void samples_print_summary(const struct samples *s, FILE *out);

/* Dump all samples as "seq,<column>" CSV. Returns 0 on success. */
int samples_write_csv(const struct samples *s, const char *path,
                      const char *column);

#endif
