// SPDX-License-Identifier: MIT
#include "gr_notify.h"

#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int gr_notify(const char *state)
{
    const char *p = getenv("NOTIFY_SOCKET");
    struct sockaddr_un a;
    socklen_t len;
    size_t n;
    int fd, rc;
    if (!p || !*p)
        return 0;
    n = strlen(p);
    if ((p[0] != '/' && p[0] != '@') || n >= sizeof a.sun_path)
        return -1;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    memcpy(a.sun_path, p, n);
    if (p[0] == '@')
        a.sun_path[0] = 0; /* abstract namespace */
    len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n);
    fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    rc = sendto(fd, state, strlen(state), MSG_NOSIGNAL, (struct sockaddr *)&a, len) < 0 ? -1 : 1;
    close(fd);
    return rc;
}

uint64_t gr_watchdog_usec(void)
{
    const char *u = getenv("WATCHDOG_USEC"), *pid = getenv("WATCHDOG_PID");
    if (!u)
        return 0;
    if (pid && strtol(pid, NULL, 10) != (long)getpid())
        return 0;
    return strtoull(u, NULL, 10);
}
