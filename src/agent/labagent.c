/*
 * labagent - run commands in the guest from Dom0.
 *
 *   labagent -l ADDR:PORT            server, runs in the guest
 *   labagent -c ADDR:PORT COMMAND    client, runs in Dom0
 *
 * The client sends one line, the server runs it with /bin/sh and sends back
 * stdout and stderr until the command exits. There is no authentication at
 * all, so only ever bind the server to the private Dom0-DomU bridge.
 */
#define _GNU_SOURCE
#include "util.h"

#include <arpa/inet.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_COMMAND 4096

static void usage(void)
{
    fprintf(stderr,
        "usage: labagent -l ADDR:PORT\n"
        "       labagent -c ADDR:PORT COMMAND...\n");
    exit(EXIT_FAILURE);
}

static int read_line(int fd, char *buf, size_t size)
{
    size_t len = 0;

    while (len + 1 < size) {
        ssize_t n = read(fd, buf + len, 1);

        if (n <= 0)
            return -1;
        if (buf[len] == '\n')
            break;
        len++;
    }
    buf[len] = '\0';
    return 0;
}

static void run_command(int conn)
{
    char cmd[MAX_COMMAND];

    if (read_line(conn, cmd, sizeof(cmd)) < 0)
        _exit(EXIT_FAILURE);

    dup2(conn, STDOUT_FILENO);
    dup2(conn, STDERR_FILENO);
    close(conn);
    execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
    _exit(127);
}

static void serve(const struct sockaddr_in *addr)
{
    int one = 1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd < 0)
        die("socket: %m");
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (bind(fd, (const struct sockaddr *)addr, sizeof(*addr)) < 0)
        die("bind: %m");
    if (listen(fd, 8) < 0)
        die("listen: %m");

    /* We never wait for the children, so let the kernel clean them up. */
    signal(SIGCHLD, SIG_IGN);
    log_msg("listening on %s:%u", inet_ntoa(addr->sin_addr), ntohs(addr->sin_port));

    for (;;) {
        int conn = accept(fd, NULL, NULL);
        pid_t pid;

        if (conn < 0)
            continue;
        pid = fork();
        if (pid == 0) {
            close(fd);
            run_command(conn);
        }
        close(conn);
    }
}

static int send_command(const struct sockaddr_in *addr, int argc, char **argv)
{
    char cmd[MAX_COMMAND] = "";
    char buf[4096];
    size_t len = 0;
    ssize_t n;
    int i, fd;

    for (i = 0; i < argc; i++) {
        int w = snprintf(cmd + len, sizeof(cmd) - len, "%s%s", i ? " " : "", argv[i]);

        if (w < 0 || (size_t)w >= sizeof(cmd) - len - 1)
            die("command too long");
        len += (size_t)w;
    }
    cmd[len++] = '\n';

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        die("socket: %m");
    if (connect(fd, (const struct sockaddr *)addr, sizeof(*addr)) < 0)
        die("connect %s:%u: %m", inet_ntoa(addr->sin_addr), ntohs(addr->sin_port));
    if (write(fd, cmd, len) != (ssize_t)len)
        die("write: %m");
    shutdown(fd, SHUT_WR);

    while ((n = read(fd, buf, sizeof(buf))) > 0)
        if (fwrite(buf, 1, (size_t)n, stdout) != (size_t)n)
            break;
    close(fd);
    return n < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}

int main(int argc, char **argv)
{
    struct sockaddr_in addr;

    if (argc < 3 || parse_endpoint(argv[2], &addr) < 0)
        usage();

    if (strcmp(argv[1], "-l") == 0 && argc == 3)
        serve(&addr);
    else if (strcmp(argv[1], "-c") == 0 && argc > 3)
        return send_command(&addr, argc - 3, argv + 3);

    usage();
}
