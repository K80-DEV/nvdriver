// SPDX-License-Identifier: MIT
// xarch_write_probe: peer WRITES only, between two CUDA devices.
//
// NOT COMPILED OR RUN: no CUDA toolchain or GPU was available when this was written.
// Build on the host:  nvcc -O2 -o xarch_write_probe xarch_write_probe.cu
//
// It never reads peer memory. A kernel on device A stores a pattern into a buffer on
// device B (posted writes over PCIe BAR1). B then copies its own buffer to the host
// (a local read on B) and the host compares. The optional copy-engine variant issues
// cudaMemcpyPeerAsync on a stream that belongs to the source device. That is meant to
// make A's copy engine push the data; whether 615.71.09 libcuda keeps that direction
// is an assumption, so it is off unless --ce is given.
//
// Exit codes: 0 pass, 1 data mismatch, 2 usage/CUDA error, 3 peer gate closed (nothing done).
#include <cuda_runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CK(x) do { cudaError_t e_ = (x); if (e_ != cudaSuccess) { \
    fprintf(stderr, "%s:%d %s -> %s\n", __FILE__, __LINE__, #x, cudaGetErrorName(e_)); exit(2); } } while (0)

__host__ __device__ static unsigned pattern(unsigned i, unsigned seed)
{
    unsigned x = i * 2654435761u ^ seed;
    x ^= x >> 13; x *= 0x5bd1e995u; x ^= x >> 15;
    return x;
}

__global__ void remote_store(unsigned *dst_on_peer, size_t n, unsigned seed)
{
    for (size_t i = blockIdx.x * (size_t)blockDim.x + threadIdx.x; i < n; i += (size_t)gridDim.x * blockDim.x)
        dst_on_peer[i] = pattern((unsigned)i, seed);   // store only; no load from peer memory
    __threadfence_system();
}

static int verify(int dev_b, const unsigned *buf_b, size_t n, unsigned seed, const char *what)
{
    unsigned *h = (unsigned *)malloc(n * sizeof(unsigned));
    if (!h) { fprintf(stderr, "malloc failed\n"); exit(2); }
    CK(cudaSetDevice(dev_b));
    CK(cudaMemcpy(h, buf_b, n * sizeof(unsigned), cudaMemcpyDeviceToHost));  // local read on B
    size_t bad = 0, first = (size_t)-1;
    for (size_t i = 0; i < n; i++)
        if (h[i] != pattern((unsigned)i, seed)) { if (first == (size_t)-1) first = i; bad++; }
    free(h);
    printf("%s: %zu words, %zu mismatches%s\n", what, n, bad, bad ? "" : " (byte-exact)");
    if (bad) printf("%s: first mismatch at word %zu\n", what, first);
    return bad ? 1 : 0;
}

int main(int argc, char **argv)
{
    int a = 0, b = 1, ce = 0, caps_only = 0;
    size_t mib = 64;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--src") && i + 1 < argc) a = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--dst") && i + 1 < argc) b = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--mib") && i + 1 < argc) mib = strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--ce")) ce = 1;
        else if (!strcmp(argv[i], "--caps-only")) caps_only = 1;
        else { fprintf(stderr, "usage: %s [--src A] [--dst B] [--mib N] [--ce] [--caps-only]\n", argv[0]); return 2; }
    }
    int ab = 0, ba = 0;
    CK(cudaDeviceCanAccessPeer(&ab, a, b));
    CK(cudaDeviceCanAccessPeer(&ba, b, a));
    printf("canAccessPeer %d->%d = %d, %d->%d = %d\n", a, b, ab, b, a, ba);
    if (caps_only) return 0;
    if (!ab) { printf("GATE_CLOSED: device %d cannot access %d; nothing attempted\n", a, b); return 3; }

    size_t n = mib * 1024 * 1024 / sizeof(unsigned);
    unsigned *buf_b = NULL, *src_a = NULL;
    CK(cudaSetDevice(b));
    CK(cudaMalloc(&buf_b, n * sizeof(unsigned)));
    CK(cudaMemset(buf_b, 0, n * sizeof(unsigned)));
    CK(cudaDeviceSynchronize());

    CK(cudaSetDevice(a));
    // Enable A -> B only. B is never given access to A, so no kernel on B can touch A's memory.
    CK(cudaDeviceEnablePeerAccess(b, 0));
    unsigned seed = 0xC0FFEEu;
    remote_store<<<256, 256>>>(buf_b, n, seed);
    CK(cudaGetLastError());
    CK(cudaDeviceSynchronize());
    int rc = verify(b, buf_b, n, seed, "sm-remote-store");

    if (ce && !rc) {
        seed ^= 0x5A5A5A5Au;
        unsigned *h = (unsigned *)malloc(n * sizeof(unsigned));
        if (!h) { fprintf(stderr, "malloc failed\n"); return 2; }
        for (size_t i = 0; i < n; i++) h[i] = pattern((unsigned)i, seed);
        CK(cudaSetDevice(a));
        CK(cudaMalloc(&src_a, n * sizeof(unsigned)));
        CK(cudaMemcpy(src_a, h, n * sizeof(unsigned), cudaMemcpyHostToDevice));
        free(h);
        cudaStream_t s;
        CK(cudaStreamCreate(&s));  // stream on the SOURCE device (push); assumption, see header
        CK(cudaMemcpyPeerAsync(buf_b, b, src_a, a, n * sizeof(unsigned), s));
        CK(cudaStreamSynchronize(s));
        CK(cudaStreamDestroy(s));
        rc |= verify(b, buf_b, n, seed, "ce-push");
        CK(cudaSetDevice(a));
        CK(cudaFree(src_a));
    }
    CK(cudaSetDevice(a));
    CK(cudaDeviceDisablePeerAccess(b));
    CK(cudaSetDevice(b));
    CK(cudaFree(buf_b));
    printf("%s\n", rc ? "FAIL" : "PASS (writes only)");
    return rc;
}
