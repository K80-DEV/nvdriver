/* SPDX-License-Identifier: MIT */
/* Minimal test harness: CHECK records a failure and continues; main returns non-zero on any. */
#ifndef GR_TEST_H
#define GR_TEST_H
#include <stdio.h>
static int gr_test_failures, gr_test_checks;
#define CHECK(cond) do { gr_test_checks++; if (!(cond)) { gr_test_failures++; \
    fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); gr_test_checks++; \
    if (_a != _b) { gr_test_failures++; fprintf(stderr, "%s:%d: CHECK_EQ failed: %s=%lld %s=%lld\n", \
    __FILE__, __LINE__, #a, _a, #b, _b); } } while (0)
#define TEST_DONE(name) do { printf("%s: %d checks, %d failures\n", name, gr_test_checks, gr_test_failures); \
    return gr_test_failures ? 1 : 0; } while (0)
#endif
