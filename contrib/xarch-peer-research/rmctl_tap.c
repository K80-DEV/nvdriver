// SPDX-License-Identifier: MIT
// rmctl_tap.so: LD_PRELOAD logger for the RM control ioctls that answer "can these two GPUs peer?".
//
// It logs NV_ESC_RM_CONTROL (ioctl nr 0x2a, type 'F') calls whose NVOS54 cmd is one of the
// P2P-caps controls. For each it writes the hClient/hObject/cmd/paramsSize, the return value and
// status, and a hex dump of the params buffer after the call. It never changes arguments or results.
// Read-only by construction: it runs in the CUDA process, not in the kernel.
//
// NVOS54 layout (repo src/nvidia/src/rmapi/server.rs, observed [O] on 580):
//   +0 hClient, +4 hObject, +8 cmd, +12 flags, +16 params (u64 user pointer), +24 paramsSize, +28 status.
// Default commands (repo src/nvidia/src/rmapi/client.rs, 580): 0x12b NV0000_CTRL_CMD_SYSTEM_GET_P2P_CAPS_V2,
// 0x13a NV0000_CTRL_CMD_SYSTEM_GET_P2P_CAPS_MATRIX. Not yet confirmed on 615.71.09 userspace.
// Override with RMCTL_TAP_CMDS="0x12b,0x13a,..." or RMCTL_TAP_CMDS=all.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define TAP_MAX_CMDS 16
#define TAP_DUMP_MAX 16384u

static int (*real_ioctl)(int, unsigned long, ...);
static uint32_t tap_cmds[TAP_MAX_CMDS];
static int tap_ncmds = -1; /* -1: not initialised; -2: all */
static FILE *tap_log;

static void tap_init(void)
{
    const char *s = getenv("RMCTL_TAP_CMDS");
    const char *path = getenv("RMCTL_TAP_LOG");
    real_ioctl = (int (*)(int, unsigned long, ...))dlsym(RTLD_NEXT, "ioctl");
    tap_log = fopen(path && *path ? path : "/dev/stderr", "a");
    if (s && strcmp(s, "all") == 0) {
        tap_ncmds = -2;
        return;
    }
    if (!s || !*s)
        s = "0x12b,0x13a";
    tap_ncmds = 0;
    while (*s && tap_ncmds < TAP_MAX_CMDS) {
        char *end;
        unsigned long v = strtoul(s, &end, 0);
        if (end == s)
            break;
        tap_cmds[tap_ncmds++] = (uint32_t)v;
        s = (*end == ',') ? end + 1 : end;
    }
}

static int tap_wanted(uint32_t cmd)
{
    if (tap_ncmds == -2)
        return 1;
    for (int i = 0; i < tap_ncmds; i++)
        if (tap_cmds[i] == cmd)
            return 1;
    return 0;
}

static uint32_t rd32(const unsigned char *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t rd64(const unsigned char *p) { uint64_t v; memcpy(&v, p, 8); return v; }

int ioctl(int fd, unsigned long req, ...)
{
    va_list ap;
    va_start(ap, req);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    if (tap_ncmds == -1)
        tap_init();
    if (!real_ioctl) {
        errno = ENOSYS;
        return -1;
    }
    int is_ctrl = _IOC_TYPE(req) == 'F' && _IOC_NR(req) == 0x2a && _IOC_SIZE(req) >= 32 && arg;
    uint32_t cmd = is_ctrl ? rd32((unsigned char *)arg + 8) : 0;
    int saved_errno;
    int ret = real_ioctl(fd, req, arg);
    saved_errno = errno;
    if (is_ctrl && tap_wanted(cmd) && tap_log) {
        const unsigned char *a = arg;
        uint32_t size = rd32(a + 24);
        const unsigned char *params = (const unsigned char *)(uintptr_t)rd64(a + 16);
        fprintf(tap_log, "RMCTL pid=%d fd=%d hClient=0x%08x hObject=0x%08x cmd=0x%x flags=0x%x size=%u ret=%d errno=%d status=0x%x\n",
                (int)getpid(), fd, rd32(a), rd32(a + 4), cmd, rd32(a + 12), size, ret,
                ret < 0 ? saved_errno : 0, rd32(a + 28));
        if (params && size) {
            uint32_t n = size < TAP_DUMP_MAX ? size : TAP_DUMP_MAX;
            for (uint32_t off = 0; off < n; off += 16) {
                /* Skip all-0xff and all-zero rows to keep V2's 8 KiB of busPeerIds readable. */
                int ff = 1, zz = 1;
                for (uint32_t i = off; i < off + 16 && i < n; i++) {
                    ff &= params[i] == 0xff;
                    zz &= params[i] == 0;
                }
                if ((ff || zz) && off != 0)
                    continue;
                fprintf(tap_log, "  %04x:", off);
                for (uint32_t i = off; i < off + 16 && i < n; i++)
                    fprintf(tap_log, " %02x", params[i]);
                fputc('\n', tap_log);
            }
        }
        fflush(tap_log);
    }
    errno = saved_errno;
    return ret;
}
