/*
 * test.c - NXFS Test Framework Implementation
 */

#include "test.h"
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include <signal.h>
#include <setjmp.h>
#include <errno.h>

/* ============================================================
 * Global context
 * ============================================================ */

static test_context_t g_ctx;
static uint32_t g_rand_state = 12345;

/* ============================================================
 * Framework init / cleanup
 * ============================================================ */

void test_init(int verbosity, int stop_on_failure)
{
    /* Preserve any suites registered by __attribute__((constructor)) functions */
    test_suite_t *saved_suites = g_ctx.suites;
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.suites = saved_suites;
    g_ctx.verbosity = verbosity;
    g_ctx.stop_on_failure = stop_on_failure;
    g_ctx.stats.min_time_ms = 1e18;
    test_rand_seed((uint32_t)time(NULL));
    test_log(LOG_INFO, "NXFS Test Framework v%s initialized", NXFS_TEST_FRAMEWORK_VERSION);
}

void test_init_with_log(int verbosity, int stop_on_failure, const char *log_path)
{
    test_init(verbosity, stop_on_failure);
    if (log_path) {
        g_ctx.log_file = fopen(log_path, "w");
        if (!g_ctx.log_file)
            fprintf(stderr, "Warning: cannot open log file %s: %s\n",
                    log_path, strerror(errno));
    }
}

void test_cleanup(void)
{
    test_suite_t *s = g_ctx.suites;
    while (s) {
        test_suite_t *next = s->next;
        /* Don't free test cases - they are statically allocated by TEST_REGISTER */
        free(s);
        s = next;
    }
    if (g_ctx.log_file)
        fclose(g_ctx.log_file);
    memset(&g_ctx, 0, sizeof(g_ctx));
}

test_context_t *test_get_context(void)
{
    return &g_ctx;
}

/* ============================================================
 * Suite / case registration
 * ============================================================ */

test_suite_t *test_suite_create(const char *name, const char *desc)
{
    test_suite_t *suite = (test_suite_t *)calloc(1, sizeof(test_suite_t));
    if (!suite) return NULL;
    suite->name = name;
    suite->description = desc;
    return suite;
}

void test_suite_add(test_suite_t *suite, test_case_t *tc)
{
    if (!suite || !tc) return;
    tc->next = suite->cases;
    suite->cases = tc;
    suite->case_count++;
}

void test_register_suite(test_suite_t *suite)
{
    if (!suite) return;
    /* Check if suite is already registered (same pointer) */
    test_suite_t *existing = g_ctx.suites;
    while (existing) {
        if (existing == suite) return;
        existing = existing->next;
    }
    suite->next = g_ctx.suites;
    g_ctx.suites = suite;
}

/* ============================================================
 * Random number generation
 * ============================================================ */

void test_rand_seed(uint32_t seed)
{
    g_rand_state = seed ? seed : 1;
}

uint32_t test_rand(void)
{
    g_rand_state ^= g_rand_state << 13;
    g_rand_state ^= g_rand_state >> 17;
    g_rand_state ^= g_rand_state << 5;
    return g_rand_state;
}

uint32_t test_rand_range(uint32_t min, uint32_t max)
{
    if (min >= max) return min;
    return min + (test_rand() % (max - min + 1));
}

/* ============================================================
 * Timing
 * ============================================================ */

double test_time_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (double)tv.tv_sec * 1000.0 + (double)tv.tv_usec / 1000.0;
}

double test_elapsed_ms(double start_ms)
{
    return test_time_ms() - start_ms;
}

/* ============================================================
 * Pattern helpers
 * ============================================================ */

void test_fill_pattern(uint8_t *buf, size_t size, uint64_t seed)
{
    uint32_t s = (uint32_t)(seed ^ (seed >> 32));
    for (size_t i = 0; i < size; i++) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        buf[i] = (uint8_t)(s & 0xFF);
    }
}

int test_check_pattern(const uint8_t *buf, size_t size, uint64_t seed)
{
    uint32_t s = (uint32_t)(seed ^ (seed >> 32));
    for (size_t i = 0; i < size; i++) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        if (buf[i] != (uint8_t)(s & 0xFF))
            return -1;
    }
    return 0;
}

/* ============================================================
 * Logging
 * ============================================================ */

static const char *level_names[] = {
    "TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL"
};

static const char *level_colors[] = {
    COLOR_CYAN, COLOR_BLUE, COLOR_GREEN, COLOR_YELLOW, COLOR_RED, COLOR_BOLD COLOR_RED
};

void test_log(log_level_t level, const char *fmt, ...)
{
    if (level < (log_level_t)g_ctx.verbosity) return;

    va_list args;
    va_start(args, fmt);

    struct timeval tv;
    gettimeofday(&tv, NULL);
    struct tm tm;
    localtime_r(&tv.tv_sec, &tm);

    /* Console output with color */
    fprintf(stderr, "%s[%02d:%02d:%02d.%03d] %s%-5s%s ",
            COLOR_BOLD, tm.tm_hour, tm.tm_min, tm.tm_sec,
            (int)(tv.tv_usec / 1000),
            level_colors[level], level_names[level], COLOR_RESET);
    vfprintf(stderr, fmt, args);
    fprintf(stderr, "\n");
    va_end(args);

    /* Log file output without color */
    if (g_ctx.log_file) {
        va_start(args, fmt);
        fprintf(g_ctx.log_file, "[%02d:%02d:%02d.%03d] %-5s ",
                tm.tm_hour, tm.tm_min, tm.tm_sec,
                (int)(tv.tv_usec / 1000), level_names[level]);
        vfprintf(g_ctx.log_file, fmt, args);
        fprintf(g_ctx.log_file, "\n");
        va_end(args);
        fflush(g_ctx.log_file);
    }
}

/* ============================================================
 * Assertion recording
 * ============================================================ */

void _test_record_pass(const char *file, int line, const char *expr)
{
    (void)file; (void)line; (void)expr;
    /* Passes are silent at normal verbosity */
}

void _test_record_fail(const char *file, int line, const char *expr, const char *fmt, ...)
{
    (void)expr;
    g_ctx.current_file = file;
    g_ctx.current_line = line;

    va_list args;
    va_start(args, fmt);
    vsnprintf(g_ctx.last_error, sizeof(g_ctx.last_error), fmt, args);
    va_end(args);

    fprintf(stderr, "  %sFAIL%s %s:%d: %s\n",
            COLOR_RED COLOR_BOLD, COLOR_RESET, file, line, g_ctx.last_error);

    if (g_ctx.log_file) {
        fprintf(g_ctx.log_file, "  FAIL %s:%d: %s\n", file, line, g_ctx.last_error);
        fflush(g_ctx.log_file);
    }
}

void _test_record_skip(const char *file, int line, const char *reason)
{
    (void)file; (void)line;
    fprintf(stderr, "  %sSKIP%s %s\n", COLOR_YELLOW, COLOR_RESET, reason);
    g_ctx.stats.skipped++;
    g_ctx.stats.total++;
}

void _test_record_error(const char *file, int line, const char *expr, const char *fmt, ...)
{
    (void)expr;
    g_ctx.current_file = file;
    g_ctx.current_line = line;

    va_list args;
    va_start(args, fmt);
    vsnprintf(g_ctx.last_error, sizeof(g_ctx.last_error), fmt, args);
    va_end(args);

    fprintf(stderr, "  %sERROR%s %s:%d: %s\n",
            COLOR_MAGENTA COLOR_BOLD, COLOR_RESET, file, line, g_ctx.last_error);

    if (g_ctx.log_file) {
        fprintf(g_ctx.log_file, "  ERROR %s:%d: %s\n", file, line, g_ctx.last_error);
        fflush(g_ctx.log_file);
    }
}

/* ============================================================
 * Test execution
 * ============================================================ */

static int run_one_test(test_case_t *tc, test_suite_t *suite)
{
    (void)suite;
    g_ctx.current_test = tc->name;
    g_ctx.current_file = NULL;
    g_ctx.current_line = 0;
    g_ctx.last_error[0] = '\0';

    double t0 = test_time_ms();
    g_ctx.test_start_ms = t0;

    fprintf(stderr, "  %s%-50s%s", COLOR_BOLD, tc->name, COLOR_RESET);
    fflush(stderr);

    int result = tc->func();

    double elapsed = test_elapsed_ms(t0);
    g_ctx.stats.total++;

    if (elapsed < g_ctx.stats.min_time_ms) g_ctx.stats.min_time_ms = elapsed;
    if (elapsed > g_ctx.stats.max_time_ms) g_ctx.stats.max_time_ms = elapsed;

    if (result == 0) {
        fprintf(stderr, " %s[OK]%s %8.1f ms\n", COLOR_GREEN COLOR_BOLD, COLOR_RESET, elapsed);
        g_ctx.stats.passed++;
    } else {
        fprintf(stderr, " %s[FAIL]%s %8.1f ms\n", COLOR_RED COLOR_BOLD, COLOR_RESET, elapsed);
        g_ctx.stats.failed++;
    }

    if (g_ctx.log_file) {
        fprintf(g_ctx.log_file, "  %s %8.1f ms %s\n",
                tc->name, elapsed, result == 0 ? "PASS" : "FAIL");
        fflush(g_ctx.log_file);
    }

    return result;
}

static int run_suite(test_suite_t *suite)
{
    fprintf(stderr, "\n%s=== Suite: %s ===%s (%s)\n",
            COLOR_BOLD COLOR_CYAN, suite->name, COLOR_RESET,
            suite->description ? suite->description : "");

    double t0 = test_time_ms();
    int suite_failures = 0;

    test_case_t *tc = suite->cases;
    /* Reverse the list to run in registration order */
    test_case_t *reversed = NULL;
    while (tc) {
        test_case_t *next = tc->next;
        tc->next = reversed;
        reversed = tc;
        tc = next;
    }

    tc = reversed;
    while (tc) {
        if (run_one_test(tc, suite) != 0) {
            suite_failures++;
            if (g_ctx.stop_on_failure) break;
        }
        tc = tc->next;
    }

    double elapsed = test_elapsed_ms(t0);
    fprintf(stderr, "%s--- Suite %s: %d failures in %.1f ms ---%s\n\n",
            suite_failures ? COLOR_RED : COLOR_GREEN,
            suite->name, suite_failures, elapsed, COLOR_RESET);

    return suite_failures;
}

int test_run_all(void)
{
    fprintf(stderr, "\n%s========================================%s\n", COLOR_BOLD, COLOR_RESET);
    fprintf(stderr, "%s  NXFS Test Suite - Running All Tests%s\n", COLOR_BOLD COLOR_CYAN, COLOR_RESET);
    fprintf(stderr, "%s========================================%s\n\n", COLOR_BOLD, COLOR_RESET);

    double t0 = test_time_ms();
    int total_failures = 0;

    test_suite_t *suite = g_ctx.suites;
    while (suite) {
        if (run_suite(suite) != 0)
            total_failures++;
        if (g_ctx.stop_on_failure && total_failures) break;
        suite = suite->next;
    }

    g_ctx.stats.total_time_ms = test_elapsed_ms(t0);
    test_print_results();

    return total_failures ? 1 : 0;
}

int test_run_suite(const char *suite_name)
{
    test_suite_t *suite = g_ctx.suites;
    while (suite) {
        if (strcmp(suite->name, suite_name) == 0)
            return run_suite(suite);
        suite = suite->next;
    }
    fprintf(stderr, "Suite '%s' not found\n", suite_name);
    return -1;
}

int test_run_test(const char *suite_name, const char *test_name)
{
    test_suite_t *suite = g_ctx.suites;
    while (suite) {
        if (strcmp(suite->name, suite_name) == 0) {
            test_case_t *tc = suite->cases;
            while (tc) {
                if (strcmp(tc->name, test_name) == 0)
                    return run_one_test(tc, suite);
                tc = tc->next;
            }
            fprintf(stderr, "Test '%s' not found in suite '%s'\n", test_name, suite_name);
            return -1;
        }
        suite = suite->next;
    }
    fprintf(stderr, "Suite '%s' not found\n", suite_name);
    return -1;
}

int test_run_filtered(const char *filter)
{
    int failures = 0;
    test_suite_t *suite = g_ctx.suites;
    while (suite) {
        test_case_t *tc = suite->cases;
        while (tc) {
            char buf[512];
            snprintf(buf, sizeof(buf), "%s.%s", suite->name, tc->name);
            if (strstr(buf, filter) || strcmp(filter, "*") == 0) {
                if (run_one_test(tc, suite) != 0)
                    failures++;
            }
            tc = tc->next;
        }
        suite = suite->next;
    }
    return failures;
}

/* ============================================================
 * Result printing
 * ============================================================ */

void test_print_results(void)
{
    test_stats_t *s = &g_ctx.stats;
    fprintf(stderr, "\n%s========================================%s\n", COLOR_BOLD, COLOR_RESET);
    fprintf(stderr, "%s  Test Results%s\n", COLOR_BOLD COLOR_CYAN, COLOR_RESET);
    fprintf(stderr, "%s========================================%s\n", COLOR_BOLD, COLOR_RESET);

    fprintf(stderr, "  Total:   %u\n", s->total);
    fprintf(stderr, "  %sPassed:  %u%s\n", COLOR_GREEN, s->passed, COLOR_RESET);
    if (s->failed)
        fprintf(stderr, "  %sFailed:  %u%s\n", COLOR_RED, s->failed, COLOR_RESET);
    else
        fprintf(stderr, "  Failed:  %u\n", s->failed);
    if (s->skipped)
        fprintf(stderr, "  %sSkipped: %u%s\n", COLOR_YELLOW, s->skipped, COLOR_RESET);
    if (s->errors)
        fprintf(stderr, "  %sErrors:  %u%s\n", COLOR_MAGENTA, s->errors, COLOR_RESET);

    fprintf(stderr, "\n  Time:    %.1f ms total\n", s->total_time_ms);
    if (s->total > 0) {
        fprintf(stderr, "  Average: %.1f ms/test\n",
                s->total_time_ms / (double)s->total);
        fprintf(stderr, "  Min:     %.1f ms\n", s->min_time_ms);
        fprintf(stderr, "  Max:     %.1f ms\n", s->max_time_ms);
    }

    double pass_rate = s->total > 0 ? (double)s->passed / (double)s->total * 100.0 : 0.0;
    if (s->failed == 0 && s->errors == 0)
        fprintf(stderr, "\n  %sALL TESTS PASSED (%.1f%%)%s\n",
                COLOR_GREEN COLOR_BOLD, pass_rate, COLOR_RESET);
    else
        fprintf(stderr, "\n  %sSOME TESTS FAILED (%.1f%% pass rate)%s\n",
                COLOR_RED COLOR_BOLD, pass_rate, COLOR_RESET);

    fprintf(stderr, "%s========================================%s\n\n", COLOR_BOLD, COLOR_RESET);

    if (g_ctx.log_file) {
        fprintf(g_ctx.log_file, "\n=== Results ===\n");
        fprintf(g_ctx.log_file, "Total: %u  Passed: %u  Failed: %u  Skipped: %u  Errors: %u\n",
                s->total, s->passed, s->failed, s->skipped, s->errors);
        fprintf(g_ctx.log_file, "Time: %.1f ms\n", s->total_time_ms);
        fflush(g_ctx.log_file);
    }
}

void test_print_summary(void)
{
    test_stats_t *s = &g_ctx.stats;
    printf("%u/%u passed (%.1f%%), %u failed, %u skipped, %.1f ms\n",
           s->passed, s->total,
           s->total > 0 ? (double)s->passed / (double)s->total * 100.0 : 0.0,
           s->failed, s->skipped, s->total_time_ms);
}
