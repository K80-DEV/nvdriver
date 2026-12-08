// SPDX-License-Identifier: MIT
#include "gr_client.h"

#include <errno.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int gr_client_connect(const char *path)
{
    struct sockaddr_un a;
    int fd;
    if (strlen(path) >= sizeof a.sun_path)
        return -1;
    fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    strcpy(a.sun_path, path);
    if (connect(fd, (struct sockaddr *)&a, sizeof a)) {
        close(fd);
        return -1;
    }
    return fd;
}

long gr_client_raw(int fd, const void *buf, size_t n, void *rep, size_t rep_len, int timeout_ms)
{
    struct pollfd p = {fd, POLLIN, 0};
    ssize_t r;
    if (send(fd, buf, n, MSG_NOSIGNAL) != (ssize_t)n)
        return -1;
    do
        r = poll(&p, 1, timeout_ms);
    while (r < 0 && errno == EINTR);
    if (r <= 0)
        return -1;
    r = recv(fd, rep, rep_len, 0);
    return r <= 0 ? -1 : (long)r;
}

static uint32_t g_seq;

int gr_client_call(int fd, uint16_t verb, const void *pl, uint16_t len, void *out, size_t out_len, int timeout_ms)
{
    unsigned char req[GR_MSG_MAX], rep[GR_MSG_MAX];
    struct gr_hdr h;
    const void *rpl;
    uint16_t rlen;
    uint32_t seq = ++g_seq;
    size_t n = gr_msg_encode(req, verb, seq, 0, pl, len);
    long r;
    if (!n)
        return -1;
    r = gr_client_raw(fd, req, n, rep, sizeof rep, timeout_ms);
    if (r < 0 || gr_msg_decode(rep, (size_t)r, &h, &rpl, &rlen) != GR_RC_OK)
        return -1;
    if (h.seq != seq || h.verb != (uint16_t)(verb | GR_V_REPLY))
        return -1;
    if (out && out_len) {
        memset(out, 0, out_len);
        memcpy(out, rpl, rlen < out_len ? rlen : out_len);
    }
    return h.rc;
}
