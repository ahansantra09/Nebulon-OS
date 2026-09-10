/*
 * nxfs_test_main.c - Master test runner
 *
 * Discovers and runs all registered test suites.
 * Supports filtering by suite name, test name, or tag.
 */

#include "framework/test.h"
#include "tools/test_volume.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *prog)
{
    fprintf(stderr, "Usage: %s [OPTIONS]\n", prog);
    fprintf(stderr, "\nOptions:\n");
    fprintf(stderr, "  -v              Verbose output (repeat for more)\n");
    fprintf(stderr, "  -s SUITE        Run only named suite\n");
    fprintf(stderr, "  -t TEST         Run only named test (suite.test)\n");
    fprintf(stderr, "  -f FILTER       Run tests matching filter string\n");
    fprintf(stderr, "  -l              List all tests and exit\n");
    fprintf(stderr, "  -q              Quiet mode (errors only)\n");
    fprintf(stderr, "  --stop          Stop on first failure\n");
    fprintf(stderr, "  --log FILE      Log output to file\n");
    fprintf(stderr, "  -h              Show this help\n");
}

static void list_all_tests(void)
{
    test_context_t *ctx = test_get_context();
    test_suite_t *suite = ctx->suites;
    while (suite) {
        printf("\n%s:\n", suite->name);
        test_case_t *tc = suite->cases;
        test_case_t *reversed = NULL;
        while (tc) {
            test_case_t *next = tc->next;
            tc->next = reversed;
            reversed = tc;
            tc = next;
        }
        tc = reversed;
        while (tc) {
            printf("  %-45s %s\n", tc->name,
                   tc->description ? tc->description : "");
            tc = tc->next;
        }
        suite = suite->next;
    }
}

int main(int argc, char **argv)
{
    int verbosity = 2;
    int stop_on_failure = 0;
    const char *suite_filter = NULL;
    const char *test_filter = NULL;
    const char *log_path = NULL;
    int list_only = 0;
    int result = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-v") == 0) verbosity++;
        else if (strcmp(argv[i], "-q") == 0) verbosity = 4;
        else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc) suite_filter = argv[++i];
        else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) test_filter = argv[++i];
        else if (strcmp(argv[i], "-l") == 0) list_only = 1;
        else if (strcmp(argv[i], "--stop") == 0) stop_on_failure = 1;
        else if (strcmp(argv[i], "--log") == 0 && i + 1 < argc) log_path = argv[++i];
        else if (strcmp(argv[i], "-h") == 0) { usage(argv[0]); return 0; }
        else { fprintf(stderr, "Unknown option: %s\n", argv[i]); usage(argv[0]); return 1; }
    }

    if (log_path)
        test_init_with_log(verbosity, stop_on_failure, log_path);
    else
        test_init(verbosity, stop_on_failure);

    if (list_only) {
        list_all_tests();
        test_cleanup();
        return 0;
    }

    if (test_filter) {
        const char *dot = strchr(test_filter, '.');
        if (dot) {
            char suite_name[256], test_name[256];
            size_t slen = (size_t)(dot - test_filter);
            strncpy(suite_name, test_filter, slen);
            suite_name[slen] = '\0';
            strcpy(test_name, dot + 1);
            result = test_run_test(suite_name, test_name);
        } else {
            result = test_run_filtered(test_filter);
        }
    } else if (suite_filter) {
        result = test_run_suite(suite_filter);
    } else {
        result = test_run_all();
    }

    test_cleanup();
    test_cleanup_all_images();
    return result;
}
