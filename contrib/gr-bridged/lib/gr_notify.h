/* SPDX-License-Identifier: MIT */
/* Minimal sd_notify(3) without libsystemd: one datagram to $NOTIFY_SOCKET. */
#ifndef GR_NOTIFY_H
#define GR_NOTIFY_H
#include <stdint.h>
/* Returns 1 if sent, 0 if NOTIFY_SOCKET is unset (not under systemd), -1 on error. */
int gr_notify(const char *state);
/* $WATCHDOG_USEC (if WATCHDOG_PID is unset or ours), else 0. */
uint64_t gr_watchdog_usec(void);
#endif
