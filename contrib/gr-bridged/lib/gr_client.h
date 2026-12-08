/* SPDX-License-Identifier: MIT */
#ifndef GR_CLIENT_H
#define GR_CLIENT_H
#include "gr_proto.h"

#include <stddef.h>
#include <stdint.h>

int gr_client_connect(const char *path);
/* Send one request and wait (timeout_ms) for its reply. Returns the reply rc (enum gr_rc),
 * or -1 on a transport error/timeout. *out receives up to out_len bytes of reply payload. */
int gr_client_call(int fd, uint16_t verb, const void *pl, uint16_t len, void *out, size_t out_len, int timeout_ms);
/* Send raw bytes (tests and `grctl raw`). Returns the reply length, or -1. */
long gr_client_raw(int fd, const void *buf, size_t n, void *rep, size_t rep_len, int timeout_ms);
#endif
