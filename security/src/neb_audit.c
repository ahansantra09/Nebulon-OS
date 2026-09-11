#include "neb_audit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>

#include <openssl/evp.h>
#include <openssl/err.h>


static int
compute_entry_hash(const NEB_AUDIT_ENTRY *entry, uint8_t hash_out[NEB_AUDIT_HASH_SIZE])
{
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (!ctx)
        return -1;

    if (EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1) {
        EVP_MD_CTX_free(ctx);
        return -1;
    }

    EVP_DigestUpdate(ctx, &entry->sequence, sizeof(entry->sequence));
    EVP_DigestUpdate(ctx, &entry->timestamp, sizeof(entry->timestamp));
    EVP_DigestUpdate(ctx, &entry->event_type, sizeof(entry->event_type));
    EVP_DigestUpdate(ctx, entry->key_id, sizeof(entry->key_id));
    EVP_DigestUpdate(ctx, entry->data_hash, sizeof(entry->data_hash));
    EVP_DigestUpdate(ctx, entry->prev_hash, sizeof(entry->prev_hash));
    EVP_DigestUpdate(ctx, entry->message, sizeof(entry->message));

    unsigned int md_len = 0;
    int ret = EVP_DigestFinal_ex(ctx, hash_out, &md_len);
    EVP_MD_CTX_free(ctx);

    return (ret == 1 && md_len == NEB_AUDIT_HASH_SIZE) ? 0 : -1;
}


void
neb_audit_init(NEB_AUDIT_STATE *state)
{
    if (!state)
        return;
    state->next_sequence = 0;
    memset(state->chain_hash, 0, NEB_AUDIT_HASH_SIZE);
    state->initialized = 1;
}


int
neb_audit_log(
    NEB_AUDIT_STATE *state,
    const char *log_path,
    NEB_AUDIT_EVENT event_type,
    const uint8_t *key_id,
    const uint8_t *data, size_t data_len,
    const char *message)
{
    if (!state || !log_path)
        return NEB_AUDIT_ERR_INVALID;

    if (!state->initialized)
        return NEB_AUDIT_ERR_INIT;

    if (state->next_sequence >= NEB_AUDIT_MAX_ENTRIES)
        return NEB_AUDIT_ERR_FULL;

    NEB_AUDIT_ENTRY entry;
    memset(&entry, 0, sizeof(entry));

    entry.sequence = state->next_sequence;
    entry.timestamp = (uint64_t)time(NULL);
    entry.event_type = (uint32_t)event_type;

    if (key_id)
        memcpy(entry.key_id, key_id, sizeof(entry.key_id));

    if (data && data_len > 0) {
        unsigned int md_len = 0;
        EVP_Digest(data, data_len, entry.data_hash, &md_len, EVP_sha256(), NULL);
    }

    memcpy(entry.prev_hash, state->chain_hash, NEB_AUDIT_HASH_SIZE);

    if (message) {
        size_t msg_len = strlen(message);
        if (msg_len >= NEB_AUDIT_MAX_MSG_LEN)
            msg_len = NEB_AUDIT_MAX_MSG_LEN - 1;
        memcpy(entry.message, message, msg_len);
    }

    if (compute_entry_hash(&entry, entry.entry_hash) != 0)
        return NEB_AUDIT_ERR_IO;

    FILE *fp = fopen(log_path, "ab");
    if (!fp)
        return NEB_AUDIT_ERR_IO;

    size_t written = fwrite(&entry, sizeof(NEB_AUDIT_ENTRY), 1, fp);
    fclose(fp);

    if (written != 1)
        return NEB_AUDIT_ERR_IO;

    memcpy(state->chain_hash, entry.entry_hash, NEB_AUDIT_HASH_SIZE);
    state->next_sequence++;

    return NEB_AUDIT_OK;
}


int
neb_audit_verify_entry(const NEB_AUDIT_ENTRY *entry, const uint8_t *prev_hash)
{
    if (!entry)
        return NEB_AUDIT_ERR_INVALID;

    if (memcmp(entry->prev_hash, prev_hash, NEB_AUDIT_HASH_SIZE) != 0)
        return NEB_AUDIT_ERR_CHAIN;

    uint8_t computed[NEB_AUDIT_HASH_SIZE];
    if (compute_entry_hash(entry, computed) != 0)
        return NEB_AUDIT_ERR_IO;

    if (memcmp(computed, entry->entry_hash, NEB_AUDIT_HASH_SIZE) != 0)
        return NEB_AUDIT_ERR_SIGNATURE;

    return NEB_AUDIT_OK;
}


int
neb_audit_verify(const char *log_path)
{
    if (!log_path)
        return -1;

    FILE *fp = fopen(log_path, "rb");
    if (!fp)
        return -1;

    int count = 0;
    uint8_t prev_hash[NEB_AUDIT_HASH_SIZE];
    memset(prev_hash, 0, NEB_AUDIT_HASH_SIZE);

    NEB_AUDIT_ENTRY entry;
    while (fread(&entry, sizeof(NEB_AUDIT_ENTRY), 1, fp) == 1) {
        if (neb_audit_verify_entry(&entry, prev_hash) != NEB_AUDIT_OK) {
            fclose(fp);
            return -1;
        }
        memcpy(prev_hash, entry.entry_hash, NEB_AUDIT_HASH_SIZE);
        count++;
    }

    fclose(fp);
    return count;
}


int
neb_audit_read(
    const char *log_path,
    NEB_AUDIT_ENTRY *entries,
    int max_entries)
{
    if (!log_path || !entries || max_entries <= 0)
        return -1;

    FILE *fp = fopen(log_path, "rb");
    if (!fp)
        return -1;

    int count = 0;
    while (count < max_entries &&
           fread(&entries[count], sizeof(NEB_AUDIT_ENTRY), 1, fp) == 1) {
        count++;
    }

    fclose(fp);
    return count;
}


int
neb_audit_get_last(const char *log_path, NEB_AUDIT_ENTRY *entry)
{
    if (!log_path || !entry)
        return -1;

    FILE *fp = fopen(log_path, "rb");
    if (!fp)
        return -1;

    int found = 0;
    while (fread(entry, sizeof(NEB_AUDIT_ENTRY), 1, fp) == 1)
        found = 1;

    fclose(fp);
    return found ? 0 : -1;
}


int
neb_audit_count(const char *log_path)
{
    if (!log_path)
        return -1;

    FILE *fp = fopen(log_path, "rb");
    if (!fp)
        return -1;

    int count = 0;
    NEB_AUDIT_ENTRY entry;
    while (fread(&entry, sizeof(NEB_AUDIT_ENTRY), 1, fp) == 1)
        count++;

    fclose(fp);
    return count;
}


const char *
neb_audit_event_str(NEB_AUDIT_EVENT event)
{
    switch (event) {
    case NEB_AUDIT_KEY_GENERATED:     return "KEY_GENERATED";
    case NEB_AUDIT_KEY_REVOKED:       return "KEY_REVOKED";
    case NEB_AUDIT_KEY_ROTATED:       return "KEY_ROTATED";
    case NEB_AUDIT_FILE_SIGNED:       return "FILE_SIGNED";
    case NEB_AUDIT_FILE_VERIFIED:     return "FILE_VERIFIED";
    case NEB_AUDIT_CERT_GENERATED:    return "CERT_GENERATED";
    case NEB_AUDIT_CERT_REVOKED:      return "CERT_REVOKED";
    case NEB_AUDIT_CRL_UPDATED:       return "CRL_UPDATED";
    case NEB_AUDIT_TIMESTAMP_CREATED: return "TIMESTAMP_CREATED";
    case NEB_AUDIT_TIMESTAMP_VERIFIED:return "TIMESTAMP_VERIFIED";
    case NEB_AUDIT_DEPLOY_COMPLETED:  return "DEPLOY_COMPLETED";
    case NEB_AUDIT_SECURITY_EVENT:    return "SECURITY_EVENT";
    case NEB_AUDIT_CUSTOM:            return "CUSTOM";
    default:                          return "UNKNOWN";
    }
}


const char *
neb_audit_result_str(NEB_AUDIT_RESULT result)
{
    switch (result) {
    case NEB_AUDIT_OK:            return "OK";
    case NEB_AUDIT_ERR_IO:        return "IO_ERROR";
    case NEB_AUDIT_ERR_FULL:      return "LOG_FULL";
    case NEB_AUDIT_ERR_INVALID:   return "INVALID";
    case NEB_AUDIT_ERR_CHAIN:     return "CHAIN_BROKEN";
    case NEB_AUDIT_ERR_SIGNATURE: return "HASH_MISMATCH";
    case NEB_AUDIT_ERR_INIT:      return "NOT_INITIALIZED";
    default:                      return "UNKNOWN_ERROR";
    }
}


int
neb_audit_export_text(const char *log_path, const char *text_path)
{
    if (!log_path || !text_path)
        return NEB_AUDIT_ERR_INVALID;

    NEB_AUDIT_ENTRY *entries = NULL;
    int count = 0;

    count = neb_audit_count(log_path);
    if (count <= 0)
        return (count == 0) ? NEB_AUDIT_OK : NEB_AUDIT_ERR_IO;

    entries = (NEB_AUDIT_ENTRY *)malloc((size_t)count * sizeof(NEB_AUDIT_ENTRY));
    if (!entries)
        return NEB_AUDIT_ERR_IO;

    int actual = neb_audit_read(log_path, entries, count);
    if (actual != count) {
        free(entries);
        return NEB_AUDIT_ERR_IO;
    }

    FILE *fp = fopen(text_path, "w");
    if (!fp) {
        free(entries);
        return NEB_AUDIT_ERR_IO;
    }

    fprintf(fp, "=== Nebulon Audit Log ===\n");
    fprintf(fp, "Entries: %d\n\n", count);

    for (int i = 0; i < actual; i++) {
        const NEB_AUDIT_ENTRY *e = &entries[i];
        char time_buf[64];
        time_t ts = (time_t)e->timestamp;
        struct tm *tm_info = gmtime(&ts);
        strftime(time_buf, sizeof(time_buf), "%Y-%m-%dT%H:%M:%SZ", tm_info);

        fprintf(fp, "--- Entry #%u ---\n", e->sequence);
        fprintf(fp, "  Timestamp: %s\n", time_buf);
        fprintf(fp, "  Event:     %s (%u)\n", neb_audit_event_str((NEB_AUDIT_EVENT)e->event_type), e->event_type);
        fprintf(fp, "  Key ID:    ");
        for (int j = 0; j < 8; j++)
            fprintf(fp, "%02x", e->key_id[j]);
        fprintf(fp, "\n");

        fprintf(fp, "  Data Hash: ");
        for (int j = 0; j < 32; j++)
            fprintf(fp, "%02x", e->data_hash[j]);
        fprintf(fp, "\n");

        fprintf(fp, "  Prev Hash: ");
        for (int j = 0; j < 32; j++)
            fprintf(fp, "%02x", e->prev_hash[j]);
        fprintf(fp, "\n");

        fprintf(fp, "  Entry Hash:");
        for (int j = 0; j < 32; j++)
            fprintf(fp, "%02x", e->entry_hash[j]);
        fprintf(fp, "\n");

        if (e->message[0] != '\0')
            fprintf(fp, "  Message:   %s\n", e->message);

        fprintf(fp, "\n");
    }

    fclose(fp);
    free(entries);
    return NEB_AUDIT_OK;
}
