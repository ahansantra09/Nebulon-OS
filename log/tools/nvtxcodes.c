/**
 * nvtxcodes.c - Standalone NVTX event-codes.csv registry tool
 *
 * Validates, queries, and analyses the event-codes.csv file used by
 * the NVTX logging subsystem.  Self-contained: no dependencies beyond libc.
 *
 * Compile: gcc -std=c17 -Wall -Wextra -o nvtxcodes nvtxcodes.c
 */

#define _GNU_SOURCE
#define _DEFAULT_SOURCE
#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ========================================================================
 *  Constants
 * ======================================================================== */

#define CSV_LINE_MAX     2048
#define FIELDS_COUNT     10
#define CODE_LEN         9   /* 8 chars + NUL */
#define COMPONENT_LEN    5   /* 4 chars + NUL */
#define EVENT_NUM_LEN    5   /* 4 chars + NUL */
#define SEVERITY_LEN     16
#define VERSION_LEN      16

static const char *EXPECTED_HEADER =
    "Code,Component,Severity,Failure,ErrorCode,Task,"
    "Message,Description,SinceVersion,Deprecated";

static const char *VALID_SEVERITIES[] = {
    "INFO", "WARN", "CRITICAL", NULL
};

/* ========================================================================
 *  CSV Row
 * ======================================================================== */

typedef struct {
    char code[CODE_LEN];
    char component[COMPONENT_LEN];
    char severity[SEVERITY_LEN];
    char failure[8];
    uint32_t error_code;
    char task[64];
    char message[256];
    char description[256];
    char since_version[VERSION_LEN];
    char deprecated[8];
    int  line_number;
} csv_row_t;

/* ========================================================================
 *  Utility helpers
 * ======================================================================== */

static void trim(char *s)
{
    if (!s)
        return;
    char *start = s;
    while (isspace((unsigned char)*start))
        start++;
    if (start != s)
        memmove(s, start, strlen(start) + 1);
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1]))
        s[--len] = '\0';
}

static bool severity_valid(const char *s)
{
    /* accept numeric (0, 1, 2) or string (INFO, WARN, CRITICAL) */
    if (strcmp(s, "0") == 0 || strcmp(s, "1") == 0 || strcmp(s, "2") == 0)
        return true;
    for (int i = 0; VALID_SEVERITIES[i]; i++)
        if (strcasecmp(s, VALID_SEVERITIES[i]) == 0) return true;
    return false;
}

static bool is_hex_digit(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') ||
           (c >= 'a' && c <= 'f');
}

static bool code_format_valid(const char *code)
{
    if (strlen(code) != 8) return false;
    /* first 4 chars: uppercase alphanumeric or underscore */
    for (int i = 0; i < 4; i++)
        if (!isupper((unsigned char)code[i]) && !isdigit((unsigned char)code[i]) &&
            code[i] != '_')
            return false;
    /* last 4 chars: hex digits */
    for (int i = 4; i < 8; i++)
        if (!is_hex_digit(code[i]))
            return false;
    return true;
}

static bool parse_field(const char **pp, char *buf, size_t bufsz)
{
    if (!pp || !*pp || !buf || bufsz == 0)
        return false;
    const char *p = *pp;
    size_t i = 0;
    int overflow = 0;

    if (*p == '"') {
        int closed = 0;
        p++;
        while (*p) {
            if (*p == '"') {
                if (p[1] == '"') {
                    if (i + 1 < bufsz) buf[i++] = '"';
                    else overflow = 1;
                    p += 2;
                    continue;
                }
                p++;
                closed = 1;
                break;
            }
            if (i + 1 < bufsz) buf[i++] = *p;
            else overflow = 1;
            p++;
        }
        if (!closed)
            return false;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p && *p != ',' && *p != '\n' && *p != '\r')
            return false;
    } else {
        while (*p && *p != ',' && *p != '\n' && *p != '\r') {
            if (i + 1 < bufsz) buf[i++] = *p;
            else overflow = 1;
            p++;
        }
    }

    buf[i] = '\0';
    if (overflow)
        return false;
    trim(buf);
    if (*p == ',')
        p++;
    *pp = p;
    return true;
}

static int parse_line(const char *line, csv_row_t *row, int lineno)
{
    if (!line || !row)
        return -1;
    memset(row, 0, sizeof(*row));
    row->line_number = lineno;

    char err_buf[32] = {0};
    const char *p = line;
    if (!parse_field(&p, row->code, sizeof(row->code)) ||
        !parse_field(&p, row->component, sizeof(row->component)) ||
        !parse_field(&p, row->severity, sizeof(row->severity)) ||
        !parse_field(&p, row->failure, sizeof(row->failure)) ||
        !parse_field(&p, err_buf, sizeof(err_buf)) ||
        !parse_field(&p, row->task, sizeof(row->task)) ||
        !parse_field(&p, row->message, sizeof(row->message)) ||
        !parse_field(&p, row->description, sizeof(row->description)) ||
        !parse_field(&p, row->since_version, sizeof(row->since_version)) ||
        !parse_field(&p, row->deprecated, sizeof(row->deprecated)))
        return -1;

    errno = 0;
    char *end = NULL;
    unsigned long value = strtoul(err_buf, &end, 10);
    if (errno != 0 || end == err_buf || *end != '\0' || value > UINT32_MAX)
        return -1;
    row->error_code = (uint32_t)value;

    while (*p == '\r' || *p == '\n' || *p == ' ' || *p == '\t')
        p++;
    return *p == '\0' ? 0 : -1;
}

static int count_fields(const char *line)
{
    int count = 1;
    bool in_quote = false;
    for (const char *p = line; *p; p++) {
        if (*p == '"') {
            in_quote = !in_quote;
        } else if (*p == ',' && !in_quote) {
            count++;
        }
    }
    return count;
}

static void usage(const char *prog)
{
    fprintf(stderr,
        "Usage: %s <command> [arguments]\n\n"
        "Commands:\n"
        "  validate <csv>           Validate the CSV file\n"
        "  lookup <CODE>            Look up a specific event code\n"
        "  list <component>         List all events for a component\n"
        "  list --severity <level>  List all events of a severity\n"
        "  check-duplicates <csv>   Check for duplicate event codes\n"
        "  unused <component>       List unused event codes for a component\n"
        "  stats <csv>              Show statistics\n"
        "\nSeverity levels: INFO WARN CRITICAL\n",
        prog);
}

/* ========================================================================
 *  CSV File Loading
 * ======================================================================== */

typedef struct {
    csv_row_t *rows;
    int        count;
    int        capacity;
    char       version[VERSION_LEN];
    bool       valid;
} csv_file_t;

static void csv_free(csv_file_t *f)
{
    free(f->rows);
    f->rows = NULL;
    f->count = 0;
    f->capacity = 0;
}

static csv_file_t csv_load(const char *path)
{
    csv_file_t f = {0};
    FILE *fp = fopen(path, "r");
    if (!fp) {
        fprintf(stderr, "error: cannot open '%s': %s\n", path, strerror(errno));
        f.valid = false;
        return f;
    }

    char line[CSV_LINE_MAX];
    int lineno = 0;

    /* line 1: version comment (optional) */
    int header_done = 0;
    if (fgets(line, sizeof(line), fp)) {
        lineno++;
        if (strncmp(line, "# nvtx-codes-version:", 21) == 0) {
            const char *v = line + 21;
            while (*v && isspace((unsigned char)*v)) v++;
            size_t len = strlen(v);
            while (len > 0 && (v[len - 1] == '\n' || v[len - 1] == '\r')) len--;
            if (len >= sizeof(f.version)) len = sizeof(f.version) - 1;
            memcpy(f.version, v, len);
            f.version[len] = '\0';
        } else {
            /* not a version comment — this is the header line, validate it */
            lineno--;
            trim(line);
            if (strcmp(line, EXPECTED_HEADER) != 0) {
                fprintf(stderr, "warning: line %d: header mismatch\n", lineno);
            }
            header_done = 1;
        }
    } else {
        fprintf(stderr, "error: empty file\n");
        fclose(fp);
        return f;
    }

    /* line 2: header (if not already consumed) */
    if (!header_done) {
        if (fgets(line, sizeof(line), fp)) {
            lineno++;
            trim(line);
            if (strcmp(line, EXPECTED_HEADER) != 0) {
                fprintf(stderr, "warning: line %d: header mismatch\n", lineno);
                fprintf(stderr, "  expected: %s\n", EXPECTED_HEADER);
                fprintf(stderr, "  got:      %s\n", line);
            }
        } else {
            fprintf(stderr, "error: no header row\n");
            fclose(fp);
            return f;
        }
    }

    /* data rows */
    f.capacity = 256;
    f.rows = calloc(f.capacity, sizeof(csv_row_t));
    if (!f.rows) {
        fprintf(stderr, "error: out of memory\n");
        fclose(fp);
        return f;
    }

    while (fgets(line, sizeof(line), fp)) {
        lineno++;
        size_t line_len = strlen(line);
        if (line_len == sizeof(line) - 1 && line[line_len - 1] != '\n' && !feof(fp)) {
            fprintf(stderr, "error: line %d: CSV row exceeds %u bytes\n",
                    lineno, (unsigned)(sizeof(line) - 1));
            csv_free(&f);
            fclose(fp);
            return f;
        }

        char tmp[CSV_LINE_MAX];
        memcpy(tmp, line, line_len + 1);
        trim(tmp);
        if (*tmp == '\0')
            continue;

        if (f.count >= f.capacity) {
            if (f.capacity > INT_MAX / 2 ||
                (size_t)(f.capacity * 2) > SIZE_MAX / sizeof(csv_row_t)) {
                fprintf(stderr, "error: CSV registry is too large\n");
                csv_free(&f);
                fclose(fp);
                return f;
            }
            int new_cap = f.capacity * 2;
            csv_row_t *new_rows = realloc(f.rows, (size_t)new_cap * sizeof(csv_row_t));
            if (!new_rows) {
                fprintf(stderr, "error: out of memory\n");
                csv_free(&f);
                fclose(fp);
                return f;
            }
            f.rows = new_rows;
            f.capacity = new_cap;
        }

        csv_row_t *row = &f.rows[f.count];
        if (parse_line(line, row, lineno) != 0) {
            fprintf(stderr, "error: line %d: malformed or overlong CSV row\n", lineno);
            csv_free(&f);
            fclose(fp);
            return f;
        }
        f.count++;
    }

    if (ferror(fp)) {
        fprintf(stderr, "error: read failure in '%s'\n", path);
        csv_free(&f);
        fclose(fp);
        return f;
    }
    if (fclose(fp) != 0) {
        csv_free(&f);
        return f;
    }
    f.valid = true;
    return f;
}

/* ========================================================================
 *  Command: validate
 * ======================================================================== */

static int cmd_validate(const char *path)
{
    FILE *fp = fopen(path, "r");
    if (!fp) {
        fprintf(stderr, "error: cannot open '%s': %s\n", path, strerror(errno));
        return 1;
    }

    int errors = 0;
    int warnings = 0;
    char line[CSV_LINE_MAX];
    int lineno = 0;

    /* line 1: version comment (optional — CSV may start directly with header) */
    int header_done = 0;
    if (fgets(line, sizeof(line), fp)) {
        lineno++;
        trim(line);
        if (strncmp(line, "# nvtx-codes-version:", 21) == 0) {
            /* version line found, continue to header */
        } else {
            /* not a version comment — this IS the header line */
            if (strcmp(line, EXPECTED_HEADER) != 0) {
                fprintf(stderr, "warning: line %d: header mismatch\n", lineno);
                warnings++;
            }
            header_done = 1;
        }
    } else {
        fprintf(stderr, "error: file is empty\n");
        fclose(fp);
        return 1;
    }

    /* line 2: header (if not already consumed) */
    if (!header_done) {
        if (fgets(line, sizeof(line), fp)) {
            lineno++;
            trim(line);
            if (strcmp(line, EXPECTED_HEADER) != 0) {
                fprintf(stderr, "warning: line %d: header mismatch\n", lineno);
                warnings++;
            }
        } else {
            fprintf(stderr, "error: line %d: missing header row\n", lineno);
            fclose(fp);
            return 1;
        }
    }

    /* data rows */
    while (fgets(line, sizeof(line), fp)) {
        lineno++;
        char tmp[CSV_LINE_MAX];
        snprintf(tmp, sizeof(tmp), "%s", line);
        trim(tmp);
        if (*tmp == '\0') continue;

        int nfields = count_fields(tmp);
        if (nfields != FIELDS_COUNT) {
            fprintf(stderr, "error: line %d: expected %d fields, got %d\n",
                    lineno, FIELDS_COUNT, nfields);
            errors++;
        }

        csv_row_t row;
        if (parse_line(line, &row, lineno) != 0) {
            fprintf(stderr, "error: line %d: malformed or overlong CSV row\\n", lineno);
            errors++;
            continue;
        }

        /* code format */
        if (!code_format_valid(row.code)) {
            fprintf(stderr, "error: line %d: invalid code format '%s' (expected 8 chars, CCCCFFFF)\n",
                    lineno, row.code);
            errors++;
        }

        /* severity */
        if (!severity_valid(row.severity)) {
            fprintf(stderr, "error: line %d: invalid severity '%s'\n", lineno, row.severity);
            errors++;
        }

        /* required fields: message, description must not be empty */
        if (row.message[0] == '\0') {
            fprintf(stderr, "warning: line %d: empty message field\n", lineno);
            warnings++;
        }
        if (row.description[0] == '\0') {
            fprintf(stderr, "warning: line %d: empty description field\n", lineno);
            warnings++;
        }

        /* boolean field */
        if (row.deprecated[0] != '\0' &&
            strcasecmp(row.deprecated, "true") != 0 &&
            strcasecmp(row.deprecated, "false") != 0) {
            fprintf(stderr, "error: line %d: Deprecated must be 'true' or 'false', got '%s'\n",
                    lineno, row.deprecated);
            errors++;
        }
    }

    fclose(fp);

    if (errors == 0 && warnings == 0)
        printf("Validation passed: %s is valid\n", path);
    else
        printf("Validation complete: %d error(s), %d warning(s)\n", errors, warnings);

    return errors > 0 ? 1 : 0;
}

/* ========================================================================
 *  Command: lookup
 * ======================================================================== */

static int cmd_lookup(const char *path, const char *code)
{
    csv_file_t f = csv_load(path);
    if (!f.valid) return 1;

    for (int i = 0; i < f.count; i++) {
        if (strcasecmp(f.rows[i].code, code) == 0) {
            const csv_row_t *r = &f.rows[i];
            printf("Code:               %s\n", r->code);
            printf("Component:          %s\n", r->component);
            printf("Severity:           %s\n", r->severity);
            printf("Failure:            %s\n", r->failure);
            printf("Error Code:         %u\n", r->error_code);
            printf("Task:               %s\n", r->task);
            printf("Message:            %s\n", r->message);
            printf("Description:        %s\n", r->description);
            printf("Since Version:      %s\n", r->since_version);
            printf("Deprecated:         %s\n", r->deprecated);
            csv_free(&f);
            return 0;
        }
    }

    fprintf(stderr, "error: event code '%s' not found\n", code);
    csv_free(&f);
    return 1;
}

/* ========================================================================
 *  Command: list
 * ======================================================================== */

static void print_table_header(void)
{
    printf("%-10s %-8s %-24s %s\n", "Code", "Severity", "Task", "Message");
    printf("%-10s %-8s %-24s %s\n", "----------", "--------", "------------------------",
           "----------------------------------------");
}

static void print_table_row(const csv_row_t *r)
{
    printf("%-10s %-8s %-24s %s\n", r->code, r->severity, r->task, r->message);
}

static int cmd_list_component(const char *path, const char *component)
{
    csv_file_t f = csv_load(path);
    if (!f.valid) return 1;

    char comp_upper[COMPONENT_LEN];
    strncpy(comp_upper, component, sizeof(comp_upper) - 1);
    comp_upper[sizeof(comp_upper) - 1] = '\0';
    for (char *p = comp_upper; *p; p++) *p = toupper((unsigned char)*p);

    int found = 0;
    print_table_header();
    for (int i = 0; i < f.count; i++) {
        if (strcasecmp(f.rows[i].component, comp_upper) == 0) {
            print_table_row(&f.rows[i]);
            found++;
        }
    }

    if (found == 0)
        printf("(no events found for component '%s')\n", comp_upper);
    else
        printf("\n%d event(s) found\n", found);

    csv_free(&f);
    return 0;
}

static int cmd_list_severity(const char *path, const char *severity)
{
    csv_file_t f = csv_load(path);
    if (!f.valid) return 1;

    char sev_upper[SEVERITY_LEN];
    strncpy(sev_upper, severity, sizeof(sev_upper) - 1);
    sev_upper[sizeof(sev_upper) - 1] = '\0';
    for (char *p = sev_upper; *p; p++) *p = toupper((unsigned char)*p);

    if (!severity_valid(sev_upper)) {
        fprintf(stderr, "error: invalid severity '%s'\n", severity);
        csv_free(&f);
        return 1;
    }

    int found = 0;
    print_table_header();
    for (int i = 0; i < f.count; i++) {
        if (strcasecmp(f.rows[i].severity, sev_upper) == 0) {
            print_table_row(&f.rows[i]);
            found++;
        }
    }

    if (found == 0)
        printf("(no events found for severity '%s')\n", sev_upper);
    else
        printf("\n%d event(s) found\n", found);

    csv_free(&f);
    return 0;
}

/* ========================================================================
 *  Command: check-duplicates
 * ======================================================================== */

static int cmd_check_duplicates(const char *path)
{
    csv_file_t f = csv_load(path);
    if (!f.valid) return 1;

    int dups = 0;
    for (int i = 0; i < f.count; i++) {
        for (int j = i + 1; j < f.count; j++) {
            if (strcasecmp(f.rows[i].code, f.rows[j].code) == 0) {
                fprintf(stderr, "duplicate: '%s' on lines %d and %d\n",
                        f.rows[i].code, f.rows[i].line_number, f.rows[j].line_number);
                dups++;
            }
        }
    }

    if (dups == 0)
        printf("No duplicates found\n");
    else
        printf("%d duplicate(s) found\n", dups);

    csv_free(&f);
    return dups > 0 ? 1 : 0;
}

/* ========================================================================
 *  Command: unused
 * ======================================================================== */

static int cmd_unused(const char *path, const char *component)
{
    csv_file_t f = csv_load(path);
    if (!f.valid) return 1;

    char comp_upper[COMPONENT_LEN];
    strncpy(comp_upper, component, sizeof(comp_upper) - 1);
    comp_upper[sizeof(comp_upper) - 1] = '\0';
    for (char *p = comp_upper; *p; p++) *p = toupper((unsigned char)*p);

    /* collect used event numbers for this component (extract from code) */
    bool used[0x10000] = {false};
    int max_num = 0;
    int comp_count = 0;

    for (int i = 0; i < f.count; i++) {
        if (strcasecmp(f.rows[i].component, comp_upper) == 0) {
            /* extract last 4 hex digits from code */
            const char *code = f.rows[i].code;
            if (strlen(code) == 8) {
                char *endp;
                unsigned long num = strtoul(code + 4, &endp, 16);
                if (*endp == '\0' && num >= 1 && num <= 0xFFFF) {
                    used[num] = true;
                    if ((int)num > max_num) max_num = (int)num;
                    comp_count++;
                }
            }
        }
    }

    if (comp_count == 0) {
        printf("No events found for component '%s'\n", comp_upper);
        csv_free(&f);
        return 0;
    }

    /* find gaps: report codes between min and max that are unused */
    /* first, find the minimum used number */
    int min_num = 0x10000;
    for (int i = 0; i < f.count; i++) {
        if (strcasecmp(f.rows[i].component, comp_upper) == 0) {
            const char *code = f.rows[i].code;
            if (strlen(code) == 8) {
                char *endp;
                unsigned long num = strtoul(code + 4, &endp, 16);
                if (*endp == '\0' && num >= 1 && num <= 0xFFFF && (int)num < min_num)
                    min_num = (int)num;
            }
        }
    }

    printf("Component: %s (%d used codes, range %04X-%04X)\n",
           comp_upper, comp_count, min_num, max_num);
    printf("Unused codes (gaps):\n");

    int gaps = 0;
    for (int n = min_num; n <= max_num; n++) {
        if (!used[n]) {
            printf("  %s%04X\n", comp_upper, n);
            gaps++;
        }
    }

    if (gaps == 0)
        printf("  (no gaps found)\n");
    else
        printf("\n%d unused code(s) found\n", gaps);

    csv_free(&f);
    return 0;
}

/* ========================================================================
 *  Command: stats
 * ======================================================================== */

static int cmd_stats(const char *path)
{
    csv_file_t f = csv_load(path);
    if (!f.valid) return 1;

    printf("Registry version: %s\n", f.version);
    printf("Total events:     %d\n\n", f.count);

    /* events per component */
    typedef struct {
        char comp[COMPONENT_LEN];
        int  count;
    } comp_stat_t;

    comp_stat_t comp_stats[64];
    int comp_count = 0;

    for (int i = 0; i < f.count; i++) {
        bool found = false;
        for (int j = 0; j < comp_count; j++) {
            if (strcmp(comp_stats[j].comp, f.rows[i].component) == 0) {
                comp_stats[j].count++;
                found = true;
                break;
            }
        }
        if (!found && comp_count < 64) {
            memcpy(comp_stats[comp_count].comp, f.rows[i].component,
                   sizeof(comp_stats[comp_count].comp) - 1);
            comp_stats[comp_count].comp[sizeof(comp_stats[comp_count].comp) - 1] = '\0';
            comp_stats[comp_count].count = 1;
            comp_count++;
        }
    }

    printf("Events per component:\n");
    for (int i = 0; i < comp_count; i++)
        printf("  %-5s %d\n", comp_stats[i].comp, comp_stats[i].count);

    /* events per severity */
    int sev_counts[3] = {0}; /* INFO, WARN, CRITICAL */
    static const char *sev_names[] = {
        "INFO", "WARN", "CRITICAL"
    };

    for (int i = 0; i < f.count; i++) {
        for (int j = 0; VALID_SEVERITIES[j]; j++) {
            if (strcasecmp(f.rows[i].severity, VALID_SEVERITIES[j]) == 0) {
                sev_counts[j]++;
                break;
            }
        }
    }

    printf("\nEvents per severity:\n");
    for (int i = 0; VALID_SEVERITIES[i]; i++)
        printf("  %-10s %d\n", sev_names[i], sev_counts[i]);

    csv_free(&f);
    return 0;
}

/* ========================================================================
 *  Main
 * ======================================================================== */

int main(int argc, char *argv[])
{
    if (argc < 2) {
        usage(argv[0]);
        return 1;
    }

    const char *cmd = argv[1];

    if (strcmp(cmd, "validate") == 0) {
        if (argc != 3) { fprintf(stderr, "usage: %s validate <csv>\n", argv[0]); return 1; }
        return cmd_validate(argv[2]);
    }

    if (strcmp(cmd, "lookup") == 0) {
        if (argc != 4) { fprintf(stderr, "usage: %s lookup <csv> <CODE>\n", argv[0]); return 1; }
        return cmd_lookup(argv[2], argv[3]);
    }

    if (strcmp(cmd, "list") == 0) {
        if (argc < 4) { fprintf(stderr, "usage: %s list <csv> <component> | %s list <csv> --severity <level>\n", argv[0], argv[0]); return 1; }
        const char *csv_path = argv[2];
        if (strcmp(argv[3], "--severity") == 0) {
            if (argc != 5) { fprintf(stderr, "usage: %s list <csv> --severity <level>\n", argv[0]); return 1; }
            return cmd_list_severity(csv_path, argv[4]);
        }
        return cmd_list_component(csv_path, argv[3]);
    }

    if (strcmp(cmd, "check-duplicates") == 0) {
        if (argc != 3) { fprintf(stderr, "usage: %s check-duplicates <csv>\n", argv[0]); return 1; }
        return cmd_check_duplicates(argv[2]);
    }

    if (strcmp(cmd, "unused") == 0) {
        if (argc != 4) { fprintf(stderr, "usage: %s unused <csv> <component>\n", argv[0]); return 1; }
        return cmd_unused(argv[2], argv[3]);
    }

    if (strcmp(cmd, "stats") == 0) {
        if (argc != 3) { fprintf(stderr, "usage: %s stats <csv>\n", argv[0]); return 1; }
        return cmd_stats(argv[2]);
    }

    fprintf(stderr, "error: unknown command '%s'\n\n", cmd);
    usage(argv[0]);
    return 1;
}
