/*
 * vchanlat - round trip over a Xen vchan (shared memory ring + event channel).
 *
 *   vchanlat -s -d PEER -p XS_PATH                 echo server (in the guest)
 *   vchanlat -d PEER -p XS_PATH [-n N] [-I US]     client (in Dom0)
 *
 * The server shares the ring pages with PEER and puts the grant references
 * in xenstore under XS_PATH. The client maps those pages. There is no
 * network stack in the way.
 */
#define _GNU_SOURCE
#include "stats.h"
#include "util.h"

#include <libxenvchan.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

struct probe {
    uint64_t seq;
    uint64_t t_send;
};

static void usage(void)
{
    fprintf(stderr,
        "usage: vchanlat -s -d PEER_DOMID -p XS_PATH\n"
        "       vchanlat -d SERVER_DOMID -p XS_PATH [-n COUNT] [-I INTERVAL_US] [-o CSV]\n");
    exit(EXIT_FAILURE);
}

static void serve(int peer, const char *path)
{
    for (;;) {
        struct libxenvchan *ch = libxenvchan_server_init(NULL, peer, path, 0, 0);
        struct probe p;

        if (!ch)
            die("vchan server init on %s failed", path);
        ch->blocking = 1;
        log_msg("vchan server ready at %s for domain %d", path, peer);

        while (libxenvchan_recv(ch, &p, sizeof(p)) == (int)sizeof(p))
            if (libxenvchan_send(ch, &p, sizeof(p)) != (int)sizeof(p))
                break;

        libxenvchan_close(ch);
        log_msg("client disconnected");
    }
}

static void measure(int peer, const char *path, long count, long interval_us,
                    const char *csv)
{
    struct libxenvchan *ch = libxenvchan_client_init(NULL, peer, path);
    struct samples s;
    uint64_t next;
    long i;

    if (!ch)
        die("cannot connect to vchan %s in domain %d", path, peer);
    ch->blocking = 1;

    samples_init(&s, (size_t)count);
    next = now_ns();
    for (i = 0; i < count; i++) {
        struct probe p = { .seq = (uint64_t)i };

        sleep_until_ns(next);
        next += (uint64_t)interval_us * NSEC_PER_USEC;

        p.t_send = now_ns();
        if (libxenvchan_send(ch, &p, sizeof(p)) != (int)sizeof(p) ||
            libxenvchan_recv(ch, &p, sizeof(p)) != (int)sizeof(p)) {
            s.lost++;
            break;
        }
        samples_add(&s, (double)(now_ns() - p.t_send) / NSEC_PER_USEC);
    }

    samples_print_summary(&s, stdout);
    if (csv && samples_write_csv(&s, csv, "rtt_us") < 0)
        die("%s: %m", csv);
    samples_free(&s);
    libxenvchan_close(ch);
}

int main(int argc, char **argv)
{
    bool server = false;
    long peer = -1, count = 1000, interval_us = 1000;
    const char *path = NULL, *csv = NULL;
    int opt;

    while ((opt = getopt(argc, argv, "sd:p:n:I:o:")) != -1) {
        switch (opt) {
        case 's': server = true; break;
        case 'd': peer = parse_long(optarg, 0, 32767, "domain id"); break;
        case 'p': path = optarg; break;
        case 'n': count = parse_long(optarg, 1, 10000000, "count"); break;
        case 'I': interval_us = parse_long(optarg, 0, 10000000, "interval"); break;
        case 'o': csv = optarg; break;
        default: usage();
        }
    }
    if (peer < 0 || !path)
        usage();

    if (server)
        serve((int)peer, path);
    else
        measure((int)peer, path, count, interval_us, csv);
    return EXIT_SUCCESS;
}
