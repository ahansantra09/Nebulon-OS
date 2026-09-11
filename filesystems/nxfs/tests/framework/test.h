/*
 * test.h - NXFS Test Framework Core
 *
 * Production-grade test framework with modular assertions,
 * hierarchical test suites, structured logging, and result tracking.
 */

#ifndef NXFS_TEST_FRAMEWORK_H
#define NXFS_TEST_FRAMEWORK_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* ============================================================
 * Version
 * ============================================================ */

#define NXFS_TEST_FRAMEWORK_VERSION "1.0.0"

/* ============================================================
 * Test result codes
 * ============================================================ */

typedef enum {
    TEST_PASS    = 0,
    TEST_FAIL    = 1,
    TEST_SKIP    = 2,
    TEST_ERROR   = 3,
    TEST_TIMEOUT = 4
} test_result_t;

/* ============================================================
 * Test statistics
 * ============================================================ */

typedef struct {
    uint32_t    passed;
    uint32_t    failed;
    uint32_t    skipped;
    uint32_t    errors;
    uint32_t    timeouts;
    uint32_t    total;
    double      total_time_ms;
    double      min_time_ms;
    double      max_time_ms;
} test_stats_t;

/* ============================================================
 * Test case definition
 * ============================================================ */

typedef struct test_case {
    const char         *name;
    const char         *suite;
    const char         *description;
    int               (*func)(void);
    uint32_t            timeout_ms;     /* 0 = no timeout */
    uint32_t            flags;
    struct test_case   *next;
} test_case_t;

/* Test case flags */
#define TEST_FLAG_UNIT       0x0001
#define TEST_FLAG_INTEGRATION 0x0002
#define TEST_FLAG_STRESS     0x0004
#define TEST_FLAG_PERF       0x0008
#define TEST_FLAG_SECURITY   0x0010
#define TEST_FLAG_FUZZ       0x0020
#define TEST_FLAG_SOAK       0x0040
#define TEST_FLAG_CRASH      0x0080
#define TEST_FLAG_SLOW       0x0100
#define TEST_FLAG_ROOT       0x0200

/* ============================================================
 * Test suite definition
 * ============================================================ */

typedef struct test_suite {
    const char         *name;
    const char         *description;
    test_case_t        *cases;
    uint32_t            case_count;
    struct test_suite  *next;
} test_suite_t;

/* ============================================================
 * Global test context
 * ============================================================ */

typedef struct {
    test_suite_t   *suites;
    test_suite_t   *current_suite;
    test_stats_t    stats;
    const char     *current_test;
    const char     *current_file;
    int             current_line;
    int             verbosity;
    int             stop_on_failure;
    FILE           *log_file;
    double          suite_start_ms;
    double          test_start_ms;
    char            last_error[1024];
} test_context_t;

/* ============================================================
 * Framework initialization
 * ============================================================ */

void test_init(int verbosity, int stop_on_failure);
void test_init_with_log(int verbosity, int stop_on_failure, const char *log_path);
void test_cleanup(void);
test_context_t *test_get_context(void);

/* ============================================================
 * Suite / case registration
 * ============================================================ */

test_suite_t *test_suite_create(const char *name, const char *desc);
void test_suite_add(test_suite_t *suite, test_case_t *tc);
void test_register_suite(test_suite_t *suite);

#define TEST_REGISTER(_SUITE_, _TCNAME_, _FUNC_, _DESC_) \
    static test_case_t _tc_##_SUITE_ ## _TCNAME_ = { \
        .name = #_TCNAME_, \
        .suite = #_SUITE_, \
        .description = _DESC_, \
        .func = _FUNC_, \
        .timeout_ms = 0, \
        .flags = 0, \
        .next = NULL \
    }; \
    __attribute__((constructor)) static void _reg_##_SUITE_ ## _TCNAME_(void) { \
        static test_suite_t *_s = NULL; \
        if (!_s) _s = test_suite_create(#_SUITE_, "Auto-generated suite"); \
        test_suite_add(_s, &_tc_##_SUITE_ ## _TCNAME_); \
        test_register_suite(_s); \
    }

#define TEST_REGISTER_SLOW(_SUITE_, _TCNAME_, _FUNC_, _DESC_) \
    static test_case_t _tc_##_SUITE_ ## _TCNAME_ = { \
        .name = #_TCNAME_, \
        .suite = #_SUITE_, \
        .description = _DESC_, \
        .func = _FUNC_, \
        .timeout_ms = 0, \
        .flags = TEST_FLAG_SLOW, \
        .next = NULL \
    }; \
    __attribute__((constructor)) static void _reg_##_SUITE_ ## _TCNAME_(void) { \
        static test_suite_t *_s = NULL; \
        if (!_s) _s = test_suite_create(#_SUITE_, "Auto-generated suite"); \
        test_suite_add(_s, &_tc_##_SUITE_ ## _TCNAME_); \
        test_register_suite(_s); \
    }

/* ============================================================
 * Test execution
 * ============================================================ */

int test_run_all(void);
int test_run_suite(const char *suite_name);
int test_run_test(const char *suite_name, const char *test_name);
int test_run_filtered(const char *filter);
void test_print_results(void);
void test_print_summary(void);

/* ============================================================
 * Assertions
 * ============================================================ */

/* Internal: do not call directly */
void _test_record_pass(const char *file, int line, const char *expr);
void _test_record_fail(const char *file, int line, const char *expr, const char *fmt, ...);
void _test_record_skip(const char *file, int line, const char *reason);
void _test_record_error(const char *file, int line, const char *expr, const char *fmt, ...);

#define TEST_PASS_MSG(msg) do { \
    _test_record_pass(__FILE__, __LINE__, msg); \
    return 0; \
} while(0)

#define TEST_FAIL_MSG(msg) do { \
    _test_record_fail(__FILE__, __LINE__, msg, "%s", msg); \
    return 1; \
} while(0)

/* Boolean assertions */
#define ASSERT_TRUE(cond) do { \
    if (!(cond)) { \
        _test_record_fail(__FILE__, __LINE__, #cond, \
            "Expected true: %s", #cond); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #cond); \
} while(0)

#define ASSERT_FALSE(cond) do { \
    if ((cond)) { \
        _test_record_fail(__FILE__, __LINE__, #cond, \
            "Expected false: %s", #cond); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #cond); \
} while(0)

/* Equality assertions */
#define ASSERT_EQ(a, b) do { \
    long long _a = (long long)(a); \
    long long _b = (long long)(b); \
    if (_a != _b) { \
        _test_record_fail(__FILE__, __LINE__, #a " == " #b, \
            "Expected %s (%lld) == %s (%lld)", #a, _a, #b, _b); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #a " == " #b); \
} while(0)

#define ASSERT_NE(a, b) do { \
    long long _a = (long long)(a); \
    long long _b = (long long)(b); \
    if (_a == _b) { \
        _test_record_fail(__FILE__, __LINE__, #a " != " #b, \
            "Expected %s (%lld) != %s (%lld)", #a, _a, #b, _b); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #a " != " #b); \
} while(0)

#define ASSERT_LT(a, b) do { \
    long long _a = (long long)(a); \
    long long _b = (long long)(b); \
    if (_a >= _b) { \
        _test_record_fail(__FILE__, __LINE__, #a " < " #b, \
            "Expected %s (%lld) < %s (%lld)", #a, _a, #b, _b); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #a " < " #b); \
} while(0)

#define ASSERT_LE(a, b) do { \
    long long _a = (long long)(a); \
    long long _b = (long long)(b); \
    if (_a > _b) { \
        _test_record_fail(__FILE__, __LINE__, #a " <= " #b, \
            "Expected %s (%lld) <= %s (%lld)", #a, _a, #b, _b); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #a " <= " #b); \
} while(0)

#define ASSERT_GT(a, b) do { \
    long long _a = (long long)(a); \
    long long _b = (long long)(b); \
    if (_a <= _b) { \
        _test_record_fail(__FILE__, __LINE__, #a " > " #b, \
            "Expected %s (%lld) > %s (%lld)", #a, _a, #b, _b); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #a " > " #b); \
} while(0)

#define ASSERT_GE(a, b) do { \
    long long _a = (long long)(a); \
    long long _b = (long long)(b); \
    if (_a < _b) { \
        _test_record_fail(__FILE__, __LINE__, #a " >= " #b, \
            "Expected %s (%lld) >= %s (%lld)", #a, _a, #b, _b); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #a " >= " #b); \
} while(0)

/* Status assertions */
#define ASSERT_OK(expr) do { \
    int _st = (expr); \
    if (_st != 0) { \
        _test_record_fail(__FILE__, __LINE__, #expr, \
            "Expected OK (0), got %d", _st); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #expr); \
} while(0)

#define ASSERT_STATUS(expr, expected) do { \
    int _st = (expr); \
    int _exp = (expected); \
    if (_st != _exp) { \
        _test_record_fail(__FILE__, __LINE__, #expr, \
            "Expected %s == %d, got %d", #expr, _exp, _st); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #expr); \
} while(0)

/* Null/pointer assertions */
#define ASSERT_NULL(ptr) do { \
    if ((ptr) != NULL) { \
        _test_record_fail(__FILE__, __LINE__, #ptr, \
            "Expected NULL pointer"); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #ptr " == NULL"); \
} while(0)

#define ASSERT_NOT_NULL(ptr) do { \
    if ((ptr) == NULL) { \
        _test_record_fail(__FILE__, __LINE__, #ptr, \
            "Expected non-NULL pointer"); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #ptr " != NULL"); \
} while(0)

/* Memory assertions */
#define ASSERT_MEM_EQ(a, b, len) do { \
    if (memcmp((a), (b), (len)) != 0) { \
        _test_record_fail(__FILE__, __LINE__, "memcmp(" #a ", " #b ")", \
            "Memory mismatch in %zu bytes", (size_t)(len)); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, "memcmp OK"); \
} while(0)

#define ASSERT_MEM_NE(a, b, len) do { \
    if (memcmp((a), (b), (len)) == 0) { \
        _test_record_fail(__FILE__, __LINE__, "memcmp(" #a ", " #b ")", \
            "Memory unexpectedly equal in %zu bytes", (size_t)(len)); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, "memcmp != OK"); \
} while(0)

#define ASSERT_MEM_ZERO(ptr, len) do { \
    static const uint8_t _zeroes[4096] = {0}; \
    size_t _l = (size_t)(len); \
    size_t _off = 0; \
    while (_off < _l) { \
        size_t _chunk = (_l - _off > 4096) ? 4096 : (_l - _off); \
        if (memcmp((uint8_t *)(ptr) + _off, _zeroes, _chunk) != 0) { \
            _test_record_fail(__FILE__, __LINE__, "memzero check", \
                "Memory not zero at offset %zu", _off); \
            return 1; \
        } \
        _off += _chunk; \
    } \
    _test_record_pass(__FILE__, __LINE__, "memzero OK"); \
} while(0)

/* String assertions */
#define ASSERT_STR_EQ(a, b) do { \
    if (strcmp((a), (b)) != 0) { \
        _test_record_fail(__FILE__, __LINE__, "strcmp(" #a ", " #b ")", \
            "Expected \"%s\" == \"%s\"", (a), (b)); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, "str equality"); \
} while(0)

#define ASSERT_STR_NE(a, b) do { \
    if (strcmp((a), (b)) == 0) { \
        _test_record_fail(__FILE__, __LINE__, "strcmp(" #a ", " #b ")", \
            "Strings unexpectedly equal: \"%s\"", (a)); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, "str inequality"); \
} while(0)

/* Skip */
#define SKIP(reason) do { \
    _test_record_skip(__FILE__, __LINE__, reason); \
    return 0; \
} while(0)

/* ============================================================
 * Utility macros
 * ============================================================ */

/* Return NXFS status assertion */
#define ASSERT_NXFS_OK(expr) do { \
    nxfs_status_t _st = (expr); \
    if (_st != NXFS_OK) { \
        _test_record_fail(__FILE__, __LINE__, #expr, \
            "NXFS error %d at %s:%d", (int)_st, __FILE__, __LINE__); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #expr); \
} while(0)

#define ASSERT_NXFS_ERR(expr, err) do { \
    nxfs_status_t _st = (expr); \
    if (_st != (err)) { \
        _test_record_fail(__FILE__, __LINE__, #expr, \
            "Expected NXFS error %d, got %d", (int)(err), (int)_st); \
        return 1; \
    } \
    _test_record_pass(__FILE__, __LINE__, #expr); \
} while(0)

/* Random number helpers for tests */
uint32_t test_rand(void);
void     test_rand_seed(uint32_t seed);
uint32_t test_rand_range(uint32_t min, uint32_t max);

/* Timing helpers */
double test_time_ms(void);
double test_elapsed_ms(double start_ms);

/* Pattern fill helpers */
void test_fill_pattern(uint8_t *buf, size_t size, uint64_t seed);
int  test_check_pattern(const uint8_t *buf, size_t size, uint64_t seed);

/* ============================================================
 * Logging
 * ============================================================ */

typedef enum {
    LOG_TRACE = 0,
    LOG_DEBUG = 1,
    LOG_INFO  = 2,
    LOG_WARN  = 3,
    LOG_ERROR = 4,
    LOG_FATAL = 5
} log_level_t;

void test_log(log_level_t level, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

#define LOG_TRACE(...) test_log(LOG_TRACE, __VA_ARGS__)
#define LOG_DEBUG(...) test_log(LOG_DEBUG, __VA_ARGS__)
#define LOG_INFO(...)  test_log(LOG_INFO, __VA_ARGS__)
#define LOG_WARN(...)  test_log(LOG_WARN, __VA_ARGS__)
#define LOG_ERROR(...) test_log(LOG_ERROR, __VA_ARGS__)
#define LOG_FATAL(...) test_log(LOG_FATAL, __VA_ARGS__)

/* ============================================================
 * Color output helpers
 * ============================================================ */

#define COLOR_RESET   "\033[0m"
#define COLOR_RED     "\033[31m"
#define COLOR_GREEN   "\033[32m"
#define COLOR_YELLOW  "\033[33m"
#define COLOR_BLUE    "\033[34m"
#define COLOR_MAGENTA "\033[35m"
#define COLOR_CYAN    "\033[36m"
#define COLOR_BOLD    "\033[1m"

#endif /* NXFS_TEST_FRAMEWORK_H */
