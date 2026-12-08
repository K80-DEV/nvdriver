// SPDX-License-Identifier: MIT
/* sd_notify wire behaviour: datagram to a path and to an abstract socket; unset = no-op;
 * WATCHDOG_USEC honoured only for our pid. */
#include "../lib/gr_notify.h"
#include "gr_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static int bind_dgram(const char *name, int abstract)
{
    struct sockaddr_un a;
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    socklen_t len;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    strcpy(a.sun_path + (abstract ? 1 : 0), name);
    len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + strlen(name) + (abstract ? 1 : 0));
    if (bind(fd, (struct sockaddr *)&a, len))
        return -1;
    return fd;
}

int main(void)
{
    char path[128], buf[64], env[160];
    int fd;
    ssize_t n;
    unsetenv("NOTIFY_SOCKET");
    CHECK_EQ(gr_notify("READY=1"), 0);
    snprintf(path, sizeof path, "%s/grn-%ld", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (long)getpid());
    fd = bind_dgram(path, 0);
    CHECK(fd >= 0);
    setenv("NOTIFY_SOCKET", path, 1);
    CHECK_EQ(gr_notify("READY=1"), 1);
    n = recv(fd, buf, sizeof buf - 1, 0);
    CHECK(n == 7 && !memcmp(buf, "READY=1", 7));
    close(fd);
    unlink(path);
    snprintf(path, sizeof path, "grn-abs-%ld", (long)getpid());
    fd = bind_dgram(path, 1);
    CHECK(fd >= 0);
    snprintf(env, sizeof env, "@%s", path);
    setenv("NOTIFY_SOCKET", env, 1);
    CHECK_EQ(gr_notify("WATCHDOG=1"), 1);
    n = recv(fd, buf, sizeof buf - 1, 0);
    CHECK(n == 10 && !memcmp(buf, "WATCHDOG=1", 10));
    close(fd);
    setenv("NOTIFY_SOCKET", "relative", 1);
    CHECK_EQ(gr_notify("READY=1"), -1);
    setenv("WATCHDOG_USEC", "30000000", 1);
    unsetenv("WATCHDOG_PID");
    CHECK_EQ(gr_watchdog_usec(), 30000000);
    setenv("WATCHDOG_PID", "1", 1);
    CHECK_EQ(gr_watchdog_usec(), 0);
    snprintf(env, sizeof env, "%ld", (long)getpid());
    setenv("WATCHDOG_PID", env, 1);
    CHECK_EQ(gr_watchdog_usec(), 30000000);
    TEST_DONE("test_notify");
}
