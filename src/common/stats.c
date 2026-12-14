#include "stats.h"
#include "util.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

void samples_init(struct samples *s, size_t capacity)
{
    memset(s, 0, sizeof(*s));
    s->cap = capacity ? capacity : 1024;
    s->v = malloc(s->cap * sizeof(*s->v));
    if (!s->v)
        die("out of memory");
}

void samples_free(struct samples *s)
{
    free(s->v);
    memset(s, 0, sizeof(*s));
}

void samples_add(struct samples *s, double us)
{
    if (s->n == s->cap) {
        size_t cap = s->cap * 2;
        double *v = realloc(s->v, cap * sizeof(*v));

        if (!v)
            die("out of memory");
        s->v = v;
        s->cap = cap;
    }
    s->v[s->n++] = us;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;

    return (x > y) - (x < y);
}

/* Nearest-rank percentile. The array must already be sorted. */
static double percentile(const double *sorted, size_t n, double q)
{
    size_t rank = (size_t)ceil(q * (double)n);

    if (rank < 1)
        rank = 1;
    return sorted[rank - 1];
}

void samples_print_summary(const struct samples *s, FILE *out)
{
    double *sorted;
    double sum = 0;
    size_t i;

    if (s->n == 0) {
        fprintf(out, "n=0 lost=%zu\n", s->lost);
        return;
    }

    sorted = malloc(s->n * sizeof(*sorted));
    if (!sorted)
        die("out of memory");
    memcpy(sorted, s->v, s->n * sizeof(*sorted));
    qsort(sorted, s->n, sizeof(*sorted), cmp_double);
    for (i = 0; i < s->n; i++)
        sum += sorted[i];

    fprintf(out,
            "n=%zu lost=%zu min=%.2f mean=%.2f p50=%.2f p90=%.2f "
            "p99=%.2f p999=%.2f max=%.2f\n",
            s->n, s->lost, sorted[0], sum / (double)s->n,
            percentile(sorted, s->n, 0.50), percentile(sorted, s->n, 0.90),
            percentile(sorted, s->n, 0.99), percentile(sorted, s->n, 0.999),
            sorted[s->n - 1]);
    free(sorted);
}

int samples_write_csv(const struct samples *s, const char *path,
                      const char *column)
{
    FILE *f = fopen(path, "w");
    size_t i;

    if (!f)
        return -1;
    fprintf(f, "seq,%s\n", column);
    for (i = 0; i < s->n; i++)
        fprintf(f, "%zu,%.3f\n", i, s->v[i]);
    return fclose(f);
}
