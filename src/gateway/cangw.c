/*
 * cangw - forward CAN frames between a SocketCAN interface and a UDP peer.
 *
 * Runs on both ends of the virtual Ethernet link. The Dom0 instance is the
 * actual gateway: frames from the guest only reach the local bus if their ID
 * is on the allow-list and the rate limit isn't exceeded. That way a broken
 * guest can't flood Dom0's bus.
 */
#define _GNU_SOURCE
#include "util.h"
#include "vehicle.h"

#include <errno.h>
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_RANGES 16

struct id_filter {
    bool any;
    int n;
    struct { canid_t lo, hi; } range[MAX_RANGES];
};

struct token_bucket {
    double rate;    /* tokens per second, 0 means unlimited */
    double burst;
    double tokens;
    uint64_t last_ns;
};

struct counters {
    uint64_t to_net;
    uint64_t to_can;
    uint64_t drop_filter;
    uint64_t drop_rate;
    uint64_t drop_invalid;
    uint64_t tx_errors;
};

struct gateway {
    const char *ifname;
    uint16_t listen_port;
    struct sockaddr_in peer;
    struct id_filter to_can;
    struct id_filter to_net;
    struct token_bucket bucket;
    uint64_t peer_timeout_ns;
    uint64_t stats_period_ns;
    const char *stats_file;
    bool print_stats;

    int can_fd;
    int udp_fd;
    struct counters cnt;
    uint64_t peer_last_ns;
    bool peer_up;
};

static volatile sig_atomic_t stop_requested;

static void on_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

static void usage(void)
{
    fprintf(stderr,
        "usage: cangw -i IFACE -l PORT -p ADDR:PORT [options]\n"
        "  -i, --can IFACE        CAN interface (e.g. vcan0)\n"
        "  -l, --listen PORT      local UDP port\n"
        "  -p, --peer ADDR:PORT   remote gateway endpoint\n"
        "  -c, --to-can LIST      IDs accepted from the peer (default: all)\n"
        "  -n, --to-net LIST      IDs forwarded to the peer (default: all)\n"
        "  -r, --rate N           max frames/s written to CAN (default: 0, unlimited)\n"
        "  -t, --timeout MS       peer silence before it is reported down (default: 200)\n"
        "  -s, --stats-file PATH  rewrite counters to PATH every period\n"
        "  -P, --period MS        stats period (default: 1000)\n"
        "  -v, --verbose          print counters to stdout every period\n"
        "LIST is 'all' or comma separated IDs and ranges, e.g. 0x100-0x1ff,0x7e8\n");
    exit(EXIT_FAILURE);
}

static void filter_parse(struct id_filter *f, const char *spec)
{
    char *copy, *tok, *save = NULL;

    memset(f, 0, sizeof(*f));
    if (strcmp(spec, "all") == 0) {
        f->any = true;
        return;
    }

    copy = strdup(spec);
    if (!copy)
        die("out of memory");
    for (tok = strtok_r(copy, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        char *dash = strchr(tok, '-');

        if (f->n == MAX_RANGES)
            die("too many ID ranges in '%s'", spec);
        if (dash)
            *dash = '\0';
        f->range[f->n].lo = (canid_t)parse_long(tok, 0, CAN_EFF_MASK, "CAN ID");
        f->range[f->n].hi = dash ?
            (canid_t)parse_long(dash + 1, 0, CAN_EFF_MASK, "CAN ID") :
            f->range[f->n].lo;
        if (f->range[f->n].hi < f->range[f->n].lo)
            die("empty ID range in '%s'", spec);
        f->n++;
    }
    free(copy);
}

static bool filter_match(const struct id_filter *f, canid_t id)
{
    int i;

    if (f->any)
        return true;
    id &= CAN_EFF_MASK;
    for (i = 0; i < f->n; i++)
        if (id >= f->range[i].lo && id <= f->range[i].hi)
            return true;
    return false;
}

static bool bucket_take(struct token_bucket *b, uint64_t now)
{
    if (b->rate <= 0)
        return true;

    b->tokens += (double)(now - b->last_ns) / NSEC_PER_SEC * b->rate;
    if (b->tokens > b->burst)
        b->tokens = b->burst;
    b->last_ns = now;

    if (b->tokens < 1.0)
        return false;
    b->tokens -= 1.0;
    return true;
}

static void format_counters(const struct gateway *gw, char *buf, size_t len)
{
    snprintf(buf, len,
             "time=%.3f peer=%s to_net=%llu to_can=%llu drop_filter=%llu "
             "drop_rate=%llu drop_invalid=%llu tx_errors=%llu\n",
             (double)boot_ns() / NSEC_PER_SEC, gw->peer_up ? "up" : "down",
             (unsigned long long)gw->cnt.to_net,
             (unsigned long long)gw->cnt.to_can,
             (unsigned long long)gw->cnt.drop_filter,
             (unsigned long long)gw->cnt.drop_rate,
             (unsigned long long)gw->cnt.drop_invalid,
             (unsigned long long)gw->cnt.tx_errors);
}

static void report(const struct gateway *gw)
{
    char line[256];

    format_counters(gw, line, sizeof(line));
    if (gw->print_stats) {
        fputs(line, stdout);
        fflush(stdout);
    }
    if (gw->stats_file) {
        char tmp[512];
        FILE *f;

        snprintf(tmp, sizeof(tmp), "%s.tmp", gw->stats_file);
        f = fopen(tmp, "w");
        if (!f)
            return;
        fputs(line, f);
        if (fclose(f) == 0)
            rename(tmp, gw->stats_file);
    }
}

static void handle_can(struct gateway *gw)
{
    struct can_frame cf;
    struct wire_frame w;
    ssize_t n;

    n = read(gw->can_fd, &cf, sizeof(cf));
    if (n != (ssize_t)sizeof(cf))
        return;

    if (!filter_match(&gw->to_net, cf.can_id)) {
        gw->cnt.drop_filter++;
        return;
    }

    wire_pack(&cf, &w);
    if (sendto(gw->udp_fd, &w, sizeof(w), 0, (struct sockaddr *)&gw->peer,
               sizeof(gw->peer)) == (ssize_t)sizeof(w))
        gw->cnt.to_net++;
    else
        gw->cnt.tx_errors++;
}

static void handle_udp(struct gateway *gw, uint64_t now)
{
    struct sockaddr_in src;
    socklen_t srclen = sizeof(src);
    struct wire_frame w;
    struct can_frame cf;
    ssize_t n;

    n = recvfrom(gw->udp_fd, &w, sizeof(w), 0, (struct sockaddr *)&src, &srclen);
    if (n < 0)
        return;

    if (src.sin_addr.s_addr != gw->peer.sin_addr.s_addr ||
        n != (ssize_t)sizeof(w) || wire_unpack(&w, &cf) < 0) {
        gw->cnt.drop_invalid++;
        return;
    }

    gw->peer_last_ns = now;
    if (!gw->peer_up) {
        gw->peer_up = true;
        log_msg("peer up");
    }

    if (!filter_match(&gw->to_can, cf.can_id)) {
        gw->cnt.drop_filter++;
        return;
    }
    if (!bucket_take(&gw->bucket, now)) {
        gw->cnt.drop_rate++;
        return;
    }

    if (write(gw->can_fd, &cf, sizeof(cf)) == (ssize_t)sizeof(cf))
        gw->cnt.to_can++;
    else
        gw->cnt.tx_errors++;
}

static void check_peer(struct gateway *gw, uint64_t now)
{
    if (gw->peer_up && now - gw->peer_last_ns > gw->peer_timeout_ns) {
        gw->peer_up = false;
        log_msg("peer down (silent for %llu ms)",
                (unsigned long long)((now - gw->peer_last_ns) / NSEC_PER_MSEC));
    }
}

static void run(struct gateway *gw)
{
    struct pollfd pfd[2] = {
        { .fd = gw->can_fd, .events = POLLIN },
        { .fd = gw->udp_fd, .events = POLLIN },
    };
    uint64_t next_report = now_ns() + gw->stats_period_ns;
    const int tick_ms = 20;

    while (!stop_requested) {
        uint64_t now;
        int rc = poll(pfd, 2, tick_ms);

        if (rc < 0 && errno != EINTR)
            die("poll: %m");

        now = now_ns();
        if (rc > 0) {
            if (pfd[0].revents & POLLIN)
                handle_can(gw);
            if (pfd[1].revents & POLLIN)
                handle_udp(gw, now);
        }

        check_peer(gw, now);
        if (now >= next_report) {
            report(gw);
            next_report = now + gw->stats_period_ns;
        }
    }
    report(gw);
}

int main(int argc, char **argv)
{
    static const struct option longopts[] = {
        { "can",        required_argument, NULL, 'i' },
        { "listen",     required_argument, NULL, 'l' },
        { "peer",       required_argument, NULL, 'p' },
        { "to-can",     required_argument, NULL, 'c' },
        { "to-net",     required_argument, NULL, 'n' },
        { "rate",       required_argument, NULL, 'r' },
        { "timeout",    required_argument, NULL, 't' },
        { "stats-file", required_argument, NULL, 's' },
        { "period",     required_argument, NULL, 'P' },
        { "verbose",    no_argument,       NULL, 'v' },
        { NULL, 0, NULL, 0 },
    };
    struct gateway gw = {
        .peer_timeout_ns = 200 * NSEC_PER_MSEC,
        .stats_period_ns = 1000 * NSEC_PER_MSEC,
    };
    bool have_peer = false;
    int opt;

    filter_parse(&gw.to_can, "all");
    filter_parse(&gw.to_net, "all");

    while ((opt = getopt_long(argc, argv, "i:l:p:c:n:r:t:s:P:v", longopts, NULL)) != -1) {
        switch (opt) {
        case 'i': gw.ifname = optarg; break;
        case 'l': gw.listen_port = (uint16_t)parse_long(optarg, 1, 65535, "port"); break;
        case 'p':
            if (parse_endpoint(optarg, &gw.peer) < 0)
                die("invalid peer '%s'", optarg);
            have_peer = true;
            break;
        case 'c': filter_parse(&gw.to_can, optarg); break;
        case 'n': filter_parse(&gw.to_net, optarg); break;
        case 'r': gw.bucket.rate = (double)parse_long(optarg, 0, 10000000, "rate"); break;
        case 't': gw.peer_timeout_ns = (uint64_t)parse_long(optarg, 1, 600000, "timeout") * NSEC_PER_MSEC; break;
        case 's': gw.stats_file = optarg; break;
        case 'P': gw.stats_period_ns = (uint64_t)parse_long(optarg, 10, 600000, "period") * NSEC_PER_MSEC; break;
        case 'v': gw.print_stats = true; break;
        default: usage();
        }
    }
    if (!gw.ifname || !gw.listen_port || !have_peer)
        usage();

    /* Let short bursts through, up to 100 ms worth of frames. */
    gw.bucket.burst = gw.bucket.rate / 10.0 > 1.0 ? gw.bucket.rate / 10.0 : 1.0;
    gw.bucket.tokens = gw.bucket.burst;
    gw.bucket.last_ns = now_ns();

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    gw.can_fd = can_open(gw.ifname);
    gw.udp_fd = udp_open(gw.listen_port);
    log_msg("%s <-> %s:%u, listening on udp/%u, rate limit %.0f frames/s",
            gw.ifname, inet_ntoa(gw.peer.sin_addr), ntohs(gw.peer.sin_port),
            gw.listen_port, gw.bucket.rate);

    run(&gw);
    return EXIT_SUCCESS;
}
