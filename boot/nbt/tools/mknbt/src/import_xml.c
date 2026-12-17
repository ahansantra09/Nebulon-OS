#define _XOPEN_SOURCE 700
#include "mknbt.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define XML_LIMIT (1024U * 1024U)
#define VALUE_LIMIT 4096U

static int xml_attr(const char *tag, const char *end, const char *wanted,
                    char *out, size_t cap)
{
    const char *p = tag + 6;
    size_t wanted_len = strlen(wanted);
    int found = 0;
    while (p < end) {
        char key[64], quote;
        size_t n = 0;
        while (p < end && (isspace((unsigned char)*p) || *p == '/' || *p == '<')) p++;
        if (p >= end || *p == '>') break;
        while (p < end && (isalnum((unsigned char)*p) || *p == '_' || *p == '-')) {
            if (n + 1 >= sizeof(key)) return -1;
            key[n++] = *p++;
        }
        key[n] = 0;
        if (!n) { fprintf(stderr, "NBT XML DEBUG: empty key for %s at offset %ld\\n", wanted, (long)(p - tag)); return -1; }
        fprintf(stderr, "NBT XML DEBUG: wanted=%s key=%s\\n", wanted, key);
        while (p < end && isspace((unsigned char)*p)) p++;
        if (p >= end || *p++ != '=') { fprintf(stderr, "NBT XML DEBUG: expected '=' after %s\\n", key); return -1; }
        while (p < end && isspace((unsigned char)*p)) p++;
        if (p >= end || (*p != '"' && *p != '\'')) { fprintf(stderr, "NBT XML DEBUG: expected quote after %s\\n", key); return -1; }
        quote = *p++;
        {
            const char *value = p;
            while (p < end && *p != quote) p++;
            if (p >= end || (size_t)(p - value) >= cap) { fprintf(stderr, "NBT XML DEBUG: unterminated/oversize value for %s\\n", key); return -1; }
            if (strlen(key) == wanted_len && !memcmp(key, wanted, wanted_len)) {
                if (found) { fprintf(stderr, "NBT XML DEBUG: duplicate %s\\n", wanted); return -1; }
                memcpy(out, value, (size_t)(p - value));
                out[p - value] = 0;
                found = 1;
            } else if (strcmp(key, "name") && strcmp(key, "nbm") &&
                       strcmp(key, "path") && strcmp(key, "priority") &&
                       strcmp(key, "active") && strcmp(key, "default") &&
                       strcmp(key, "recovery") && strcmp(key, "guid") &&
                       strcmp(key, "disk") && strcmp(key, "partition")) { fprintf(stderr, "NBT XML DEBUG: unknown key %s\\n", key); return -1; }
            p++;
        }
    }
    return found;
}

static int read_partition_guid(const char *disk, unsigned partition, char *out, size_t cap)
{
    FILE *f;
    unsigned char header[512], entry[128];
    unsigned long long entries_lba;
    unsigned entry_size;
    long offset;
    if (!disk || !partition || !out || cap < 37) return -1;
    f = fopen(disk, "rb");
    if (!f) return -1;
    if (fseek(f, 512, SEEK_SET) || fread(header, 1, sizeof(header), f) != sizeof(header) ||
        memcmp(header, "EFI PART", 8) != 0) { fclose(f); return -1; }
    memcpy(&entries_lba, header + 72, sizeof(entries_lba));
    memcpy(&entry_size, header + 84, sizeof(entry_size));
    if (entry_size != 128 || entries_lba > (unsigned long long)LONG_MAX / 512ULL) {
        fclose(f); return -1;
    }
    offset = (long)(entries_lba * 512ULL) + (long)((partition - 1U) * entry_size);
    if (fseek(f, offset, SEEK_SET) || fread(entry, 1, sizeof(entry), f) != sizeof(entry)) {
        fclose(f); return -1;
    }
    fclose(f);
    if (snprintf(out, cap,
        "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X",
        (unsigned)entry[19], (unsigned)entry[18], (unsigned)entry[17], (unsigned)entry[16],
        (unsigned)entry[21], (unsigned)entry[20], (unsigned)entry[23], (unsigned)entry[22],
        (unsigned)entry[24], (unsigned)entry[25], (unsigned)entry[26], (unsigned)entry[27],
        (unsigned)entry[28], (unsigned)entry[29], (unsigned)entry[30], (unsigned)entry[31]) != 36) return -1;
    return 0;
}

static int expand_guid_path(char *path, size_t cap, const char *disk, unsigned partition)
{
    const char *token = "{GUID}";
    char guid[40], expanded[VALUE_LIMIT];
    char *where = strstr(path, token);
    size_t prefix, suffix;
    if (!where) return 0;
    if (strstr(where + strlen(token), token) ||
        read_partition_guid(disk, partition, guid, sizeof(guid)) != 0) return -1;
    prefix = (size_t)(where - path);
    suffix = strlen(where + strlen(token));
    if (prefix + strlen(guid) + suffix + 3 > cap) return -1;
    memcpy(expanded, path, prefix);
    expanded[prefix] = '{';
    memcpy(expanded + prefix + 1, guid, strlen(guid));
    expanded[prefix + 1 + strlen(guid)] = '}';
    memcpy(expanded + prefix + strlen(guid) + 2, where + strlen(token), suffix + 1);
    strcpy(path, expanded);
    return 0;
}

static int xml_bool(const char *s, int *v)
{
    if (!s[0] || !strcmp(s, "false") || !strcmp(s, "0")) { *v = 0; return 0; }
    if (!strcmp(s, "true") || !strcmp(s, "1")) { *v = 1; return 0; }
    return -1;
}

static int resolve_disk_path(const char *source, const char *disk,
                            char *out, size_t cap)
{
    const char *slash;
    size_t prefix;
    int written;
    if (!source || !disk || !out || !cap) return -1;
    if (disk[0] == '/') {
        if (strlen(disk) >= cap) return -1;
        strcpy(out, disk);
        return 0;
    }
    slash = strrchr(source, '/');
    if (!slash) {
        if (strlen(disk) >= cap) return -1;
        strcpy(out, disk);
        return 0;
    }
    prefix = (size_t)(slash - source) + 1;
    written = snprintf(out, cap, "%.*s%s", (int)prefix, source, disk);
    return written < 0 || (size_t)written >= cap ? -1 : 0;
}

static int import_entry(const char *tag, const char *end, const char *out,
                        const char *source_path, unsigned *count)
{
    char name[VALUE_LIMIT] = "", nbm[VALUE_LIMIT] = "", priority_s[32] = "";
    char active_s[8] = "", default_s[8] = "", recovery_s[8] = "";
    char guid[64] = "", disk[VALUE_LIMIT] = "", resolved_disk[VALUE_LIMIT] = "", partition_s[32] = "";
    CLI_CONTEXT c;
    char *tail;
    long priority;
    int active, def, recovery;
    if (xml_attr(tag, end, "name", name, sizeof(name)) != 1) {
        fprintf(stderr, "NBT XML: entry has missing/invalid name attribute\\n"); return -1;
    }
    {
        int rc = xml_attr(tag, end, "nbm", nbm, sizeof(nbm));
        if (rc < 0) { fprintf(stderr, "NBT XML: entry has malformed attributes\\n"); return -1; }
        if (rc == 0 && xml_attr(tag, end, "path", nbm, sizeof(nbm)) != 1) {
            fprintf(stderr, "NBT XML: entry needs nbm= or path=\\n"); return -1;
        }
    }
    {
        int priority_rc = xml_attr(tag, end, "priority", priority_s, sizeof(priority_s));
        if (priority_rc != 1 || !name[0] || !nbm[0]) {
            fprintf(stderr, "NBT XML: entry fields invalid (name='%s', nbm='%s', priority='%s', priority_rc=%d)\\n",
                    name, nbm, priority_s, priority_rc);
            return -1;
        }
    }
    if (xml_attr(tag, end, "active", active_s, sizeof(active_s)) < 0 ||
        xml_attr(tag, end, "default", default_s, sizeof(default_s)) < 0 ||
        xml_attr(tag, end, "recovery", recovery_s, sizeof(recovery_s)) < 0 ||
        xml_attr(tag, end, "guid", guid, sizeof(guid)) < 0 ||
        xml_attr(tag, end, "disk", disk, sizeof(disk)) < 0 ||
        xml_attr(tag, end, "partition", partition_s, sizeof(partition_s)) < 0)
        { fprintf(stderr, "NBT XML: malformed optional entry attribute\\n"); return -1; }
    if (partition_s[0]) {
        const char *image_override = getenv("NEBULON_IMAGE");
        unsigned long part;
        errno = 0; part = strtoul(partition_s, &tail, 10);
        if (errno || !tail || *tail || !part || part > UINT32_MAX || !disk[0]) return -1;
        if (image_override && image_override[0]) {
            if (strlen(image_override) >= sizeof(resolved_disk)) {
                fprintf(stderr, "NBT XML: image override path too long\\n"); return -1;
            }
            strcpy(resolved_disk, image_override);
        } else if (resolve_disk_path(source_path, disk, resolved_disk, sizeof(resolved_disk)) != 0) {
            fprintf(stderr, "NBT XML: unable to resolve disk image path\\n"); return -1;
        }
        if (expand_guid_path(nbm, sizeof(nbm), resolved_disk, (unsigned)part) != 0) {
            fprintf(stderr, "NBT XML: unable to read partition %lu GUID from %s\\n", part, resolved_disk); return -1;
        }
    } else if (strstr(nbm, "{GUID}") || disk[0]) return -1;
    if (xml_bool(active_s, &active) || xml_bool(default_s, &def) ||
        xml_bool(recovery_s, &recovery)) {
        fprintf(stderr, "NBT XML: invalid boolean attribute\\n"); return -1;
    }
    errno = 0;
    priority = strtol(priority_s, &tail, 10);
    if (errno || !tail || *tail || priority == 0 || priority < -1 || priority > 2147483647L) {
        fprintf(stderr, "NBT XML: invalid priority value '%s'\\n", priority_s); return -1;
    }
    if ((priority == -1 && active) || (priority != -1 && recovery) ||
        (def && priority == -1)) {
        fprintf(stderr, "NBT XML: inconsistent priority/active/default/recovery flags\\n"); return -1;
    }
    memset(&c, 0, sizeof(c));
    c.file = out; c.name = name; c.nbm = nbm;
    c.priority = (int32_t)priority; c.has_priority = 1;
    if (active) c.flags |= NBT_ENTRY_ACTIVE;
    if (def) c.flags |= NBT_ENTRY_DEFAULT;
    if (recovery || priority == -1) c.flags |= NBT_ENTRY_RECOVERY;
    if (guid[0]) { c.guid = guid; c.has_guid = 1; }
    if (partition_s[0]) {
        unsigned long part;
        errno = 0; part = strtoul(partition_s, &tail, 10);
        if (errno || !tail || *tail || !part || part > UINT32_MAX) return -1;
        c.partition_id = (uint32_t)part; c.has_partition_id = 1;
        c.disk = resolved_disk;
    }
    if (command_add(&c) != 0) {
        fprintf(stderr, "NBT XML: could not add entry '%s'\\n", name); return -1;
    }
    (*count)++;
    return 0;
}

int command_import(CLI_CONTEXT *context)
{
    FILE *f = NULL;
    char *data = NULL, *tmp = NULL;
    long length;
    size_t got, cap;
    const char *p, *root, *root_end;
    unsigned count = 0;
    int result = 1;
    CLI_CONTEXT initial;
    if (!context || !context->source || !context->file) return 2;
    f = fopen(context->source, "rb");
    if (!f) { perror(context->source); return 1; }
    if (fseek(f, 0, SEEK_END) || (length = ftell(f)) < 0 ||
        (unsigned long)length > XML_LIMIT || fseek(f, 0, SEEK_SET)) {
        fprintf(stderr, "NBT XML: invalid/oversized input\n"); goto done;
    }
    data = malloc((size_t)length + 1);
    if (!data) goto done;
    got = fread(data, 1, (size_t)length, f);
    if (got != (size_t)length || ferror(f)) { fprintf(stderr, "NBT XML: read failed\n"); goto done; }
    data[got] = 0;
    if (memchr(data, 0, got) || strstr(data, "<!DOCTYPE") || strstr(data, "<!ENTITY")) {
        fprintf(stderr, "NBT XML: invalid XML or DTD/entity declarations are forbidden\n"); goto done;
    }
    fclose(f); f = NULL;
    root = strstr(data, "<nbt>");
    if (!root) { fprintf(stderr, "NBT XML: expected <nbt> root\n"); goto done; }
    root_end = strstr(root + 5, "</nbt>");
    if (!root_end) { fprintf(stderr, "NBT XML: missing </nbt>\n"); goto done; }
    if (strstr(root_end + 6, "<entry")) { fprintf(stderr, "NBT XML: entry outside root\n"); goto done; }
    cap = strlen(context->file) + 16;
    tmp = malloc(cap);
    if (!tmp) goto done;
    snprintf(tmp, cap, "%s.tmp.XXXXXX", context->file);
    {
        int fd = mkstemp(tmp);
        if (fd < 0) { perror("NBT temporary file"); goto done; }
        close(fd);
    }
    memset(&initial, 0, sizeof(initial));
    initial.file = tmp;
    if (command_create(&initial) != 0) goto done;
    p = root + 5;
    while (p < root_end) {
        const char *tag_end;
        while (p < root_end && isspace((unsigned char)*p)) p++;
        if (p == root_end) break;
        if (strncmp(p, "<entry", 6) != 0) {
            fprintf(stderr, "NBT XML: only <entry ... /> elements are allowed inside <nbt>\n"); goto done;
        }
        tag_end = strchr(p, '>');
        if (!tag_end || tag_end >= root_end || tag_end == p || tag_end[-1] != '/') {
            fprintf(stderr, "NBT XML: each entry must be an empty element (<entry ... />)\n"); goto done;
        }
        if (import_entry(p, tag_end, tmp, context->source, &count) != 0) {
            fprintf(stderr, "NBT XML: invalid entry near byte %zu\n", (size_t)(p - data)); goto done;
        }
        p = tag_end + 1;
    }
    if (!count) { fprintf(stderr, "NBT XML: no <entry> elements found\n"); goto done; }
    if (chmod(tmp, 0644) != 0) { perror("NBT output permissions"); goto done; }
    if (rename(tmp, context->file) != 0) { perror("NBT output"); goto done; }
    printf("Imported %u entries from %s into %s\n", count, context->source, context->file);
    result = 0;
done:
    if (f) fclose(f);
    if (tmp) { if (result) unlink(tmp); free(tmp); }
    free(data);
    return result;
}
