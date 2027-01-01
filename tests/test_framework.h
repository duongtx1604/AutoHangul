#ifndef AUTOHANGUL_TEST_FRAMEWORK_H
#define AUTOHANGUL_TEST_FRAMEWORK_H

#include <stdio.h>
#include <windows.h>

static int g_tf_pass = 0;
static int g_tf_fail = 0;
static int g_tf_cur_failed = 0;

#define TF_ASSERT(cond) do { \
    if (!(cond)) { \
        printf("    ASSERT FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        g_tf_cur_failed = 1; \
    } \
} while (0)

#define TF_ASSERT_EQ(actual, expected) do { \
    long long _a = (long long)(actual); \
    long long _e = (long long)(expected); \
    if (_a != _e) { \
        printf("    ASSERT_EQ FAILED at %s:%d: %s == %lld (expected %lld)\n", \
               __FILE__, __LINE__, #actual, _a, _e); \
        g_tf_cur_failed = 1; \
    } \
} while (0)

#define TF_ASSERT_WSTR_EQ(actual, expected) do { \
    if (lstrcmpW((actual), (expected)) != 0) { \
        printf("    ASSERT_WSTR_EQ FAILED at %s:%d: got [%ls] expected [%ls]\n", \
               __FILE__, __LINE__, (actual), (expected)); \
        g_tf_cur_failed = 1; \
    } \
} while (0)

#define TF_RUN(fn) do { \
    g_tf_cur_failed = 0; \
    fn(); \
    if (g_tf_cur_failed) { \
        g_tf_fail++; \
        printf("  [FAIL] %s\n", #fn); \
    } else { \
        g_tf_pass++; \
        printf("  [PASS] %s\n", #fn); \
    } \
    fflush(stdout); \
} while (0)

static double TfNowMs(void) {
    static LARGE_INTEGER freq = {0};
    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart * 1000.0 / (double)freq.QuadPart;
}

static int TfSummary(const char *suiteName) {
    printf("--------------------------------------------------\n");
    printf("%s: %d PASSED, %d FAILED\n", suiteName, g_tf_pass, g_tf_fail);
    printf("--------------------------------------------------\n");
    return g_tf_fail ? 1 : 0;
}

#endif /* AUTOHANGUL_TEST_FRAMEWORK_H */
