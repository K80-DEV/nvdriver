// Offline driver for rmctl_tap.so: issues NV_ESC_RM_CONTROL-shaped ioctls on /dev/null.
// The ioctls fail with ENOTTY; the tap must still log the request and the (unchanged) params.
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

struct nvos54 { uint32_t hClient, hObject, cmd, flags; uint64_t params; uint32_t paramsSize, status; };

static void put32(unsigned char *p, uint32_t off, uint32_t v) { memcpy(p + off, &v, 4); }

int main(void)
{
    int fd = open("/dev/null", O_RDWR);
    if (fd < 0) return 2;
    unsigned long req = _IOWR('F', 0x2a, struct nvos54);
    static unsigned char v2[8348], mat[1352], other[64];
    memset(v2, 0xff, sizeof v2);
    memset(v2, 0, 0x9c);
    put32(v2, 0, 0x400); put32(v2, 4, 0x8300); put32(v2, 0x80, 2);
    put32(v2, 0x84, 0x47);
    const unsigned char st[12] = {0, 0, 5, 5, 0, 5, 0, 5, 5, 0, 0, 0};
    memcpy(v2 + 0x90, st, sizeof st);
    put32(mat, 0, 2); put32(mat, 8, 0x400); put32(mat, 12, 0x8300);
    put32(mat, 72 + 4 * 0, 0x67); put32(mat, 72 + 4 * 1, 0x00);
    put32(mat, 72 + 4 * 8, 0x00); put32(mat, 72 + 4 * 9, 0x67);
    mat[840 + 1] = 3;
    struct nvos54 a = { 0xc1d00001, 0xc1d00001, 0x12b, 0, (uintptr_t)v2, sizeof v2, 0 };
    int r1 = ioctl(fd, req, &a);
    struct nvos54 b = { 0xc1d00001, 0xc1d00001, 0x13a, 0, (uintptr_t)mat, sizeof mat, 0 };
    int r2 = ioctl(fd, req, &b);
    struct nvos54 c = { 0xc1d00001, 0xc1d00001, 0x999, 0, (uintptr_t)other, sizeof other, 0 };
    int r3 = ioctl(fd, req, &c);
    int r4 = ioctl(fd, _IOWR('G', 0x2a, struct nvos54), &a);  // wrong type: must not be logged
    printf("ioctl rets %d %d %d %d (expected -1: /dev/null)\n", r1, r2, r3, r4);
    close(fd);
    return 0;
}
