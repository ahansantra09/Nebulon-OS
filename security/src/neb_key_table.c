/*
 * neb_key_table.c - Trusted Key Table with Revocation Support
 *
 * Pure key management. No file-type-specific logic.
 *
 * Nebulon Security Module v2.0
 */

#include "neb_key_table.h"
#include <string.h>
#include <openssl/evp.h>
#include <time.h>

/* ================================================================
 * Internal State
 * ================================================================ */

static NEB_KEY_ENTRY  g_trusted_keys[NEB_MAX_TRUSTED_KEYS];
static int            g_key_count;

static uint8_t        g_revoked_ids[NEB_MAX_REVOKED_KEYS][NEB_KEY_ID_SIZE];
static int            g_revoked_count;

static NEB_AUDIT_ENTRY g_audit[NEB_MAX_AUDIT_ENTRIES];
static int            g_audit_count;

/* ================================================================
 * Helpers
 * ================================================================ */

static void audit_log(NEB_AUDIT_EVENT event, const uint8_t key_id[NEB_KEY_ID_SIZE],
                      uint32_t details)
{
    int idx;
    if (g_audit_count < NEB_MAX_AUDIT_ENTRIES) {
        idx = g_audit_count++;
    } else {
        /* Ring-buffer: shift out oldest */
        memmove(g_audit, g_audit + 1,
                (NEB_MAX_AUDIT_ENTRIES - 1) * sizeof(NEB_AUDIT_ENTRY));
        idx = NEB_MAX_AUDIT_ENTRIES - 1;
    }
    memset(&g_audit[idx], 0, sizeof(NEB_AUDIT_ENTRY));
    g_audit[idx].timestamp = (uint64_t)time(NULL);
    g_audit[idx].event_type = (uint8_t)event;
    if (key_id) {
        memcpy(g_audit[idx].key_id, key_id, NEB_KEY_ID_SIZE);
    }
    g_audit[idx].details = details;
}

static int key_id_match(const uint8_t a[NEB_KEY_ID_SIZE],
                        const uint8_t b[NEB_KEY_ID_SIZE])
{
    return neb_consttime_memcmp(a, b, NEB_KEY_ID_SIZE) == 0;
}

static int is_revoked_id(const uint8_t key_id[NEB_KEY_ID_SIZE])
{
    int i;
    for (i = 0; i < g_revoked_count; i++) {
        if (key_id_match(g_revoked_ids[i], key_id)) {
            return 1;
        }
    }
    return 0;
}

/* ================================================================
 * Initialization
 * ================================================================ */

void neb_key_table_init(void)
{
    memset(g_trusted_keys, 0, sizeof(g_trusted_keys));
    g_key_count = 0;

    memset(g_revoked_ids, 0, sizeof(g_revoked_ids));
    g_revoked_count = 0;

    memset(g_audit, 0, sizeof(g_audit));
    g_audit_count = 0;
}

/* ================================================================
 * Add
 * ================================================================ */

int neb_key_table_add(
    const uint8_t pubkey[32],
    uint16_t key_version,
    uint16_t min_security_version,
    uint64_t expires_at,
    uint8_t policy_flags)
{
    NEB_KEY_ENTRY *entry;
    int i;
    uint8_t hash[32];
    unsigned int md_len = 32;

    if (!pubkey) return -1;
    if (g_key_count >= NEB_MAX_TRUSTED_KEYS) return -1;

    /* Compute key_id = SHA-256(pubkey)[0..7] */
    EVP_Digest(pubkey, 32, hash, &md_len, EVP_sha256(), NULL);

    /* Duplicate check */
    for (i = 0; i < g_key_count; i++) {
        if (key_id_match(g_trusted_keys[i].key_id, hash)) {
            return -1;
        }
    }

    entry = &g_trusted_keys[g_key_count++];
    memset(entry, 0, sizeof(NEB_KEY_ENTRY));
    memcpy(entry->pubkey, pubkey, 32);
    memcpy(entry->key_id, hash, NEB_KEY_ID_SIZE);
    entry->key_version = key_version;
    entry->min_security_version = min_security_version;
    entry->created_at = 0; /* caller may set externally */
    entry->expires_at = expires_at;
    entry->enabled = 1;
    entry->revoked = 0;
    entry->policy_flags = policy_flags;

    audit_log(NEB_AUDIT_KEY_ADDED, entry->key_id, 0);
    return 0;
}

/* ================================================================
 * Remove
 * ================================================================ */

int neb_key_table_remove(const uint8_t key_id[NEB_KEY_ID_SIZE])
{
    int i;
    if (!key_id) return -1;

    for (i = 0; i < g_key_count; i++) {
        if (key_id_match(g_trusted_keys[i].key_id, key_id)) {
            audit_log(NEB_AUDIT_KEY_REMOVED, key_id, 0);
            /* Shift remaining entries */
            if (i < g_key_count - 1) {
                memmove(&g_trusted_keys[i], &g_trusted_keys[i + 1],
                        (g_key_count - 1 - i) * sizeof(NEB_KEY_ENTRY));
            }
            g_key_count--;
            memset(&g_trusted_keys[g_key_count], 0, sizeof(NEB_KEY_ENTRY));
            return 0;
        }
    }
    return -1;
}

/* ================================================================
 * Revoke / Unrevoke
 * ================================================================ */

int neb_key_table_revoke(
    const uint8_t key_id[NEB_KEY_ID_SIZE],
    NEB_REVOK_REASON reason)
{
    NEB_KEY_ENTRY *entry;
    if (!key_id) return -1;

    entry = (NEB_KEY_ENTRY *)neb_key_table_lookup(key_id);
    if (!entry) return -1;

    entry->revoked = 1;

    /* Add to revoked IDs list if not already present */
    if (!is_revoked_id(key_id) && g_revoked_count < NEB_MAX_REVOKED_KEYS) {
        memcpy(g_revoked_ids[g_revoked_count], key_id, NEB_KEY_ID_SIZE);
        g_revoked_count++;
    }

    audit_log(NEB_AUDIT_KEY_REVOKED, key_id, (uint32_t)reason);
    return 0;
}

int neb_key_table_unrevoke(const uint8_t key_id[NEB_KEY_ID_SIZE])
{
    NEB_KEY_ENTRY *entry;
    int i;
    if (!key_id) return -1;

    entry = (NEB_KEY_ENTRY *)neb_key_table_lookup(key_id);
    if (!entry) return -1;

    entry->revoked = 0;

    /* Remove from revoked IDs list */
    for (i = 0; i < g_revoked_count; i++) {
        if (key_id_match(g_revoked_ids[i], key_id)) {
            if (i < g_revoked_count - 1) {
                memmove(g_revoked_ids[i], g_revoked_ids[i + 1],
                        (g_revoked_count - 1 - i) * NEB_KEY_ID_SIZE);
            }
            g_revoked_count--;
            memset(g_revoked_ids[g_revoked_count], 0, NEB_KEY_ID_SIZE);
            break;
        }
    }

    audit_log(NEB_AUDIT_KEY_UNREVOKED, key_id, 0);
    return 0;
}

/* ================================================================
 * Disable / Enable
 * ================================================================ */

int neb_key_table_disable(const uint8_t key_id[NEB_KEY_ID_SIZE])
{
    NEB_KEY_ENTRY *entry;
    if (!key_id) return -1;

    entry = (NEB_KEY_ENTRY *)neb_key_table_lookup(key_id);
    if (!entry) return -1;

    entry->enabled = 0;
    audit_log(NEB_AUDIT_KEY_DISABLED, key_id, 0);
    return 0;
}

int neb_key_table_enable(const uint8_t key_id[NEB_KEY_ID_SIZE])
{
    NEB_KEY_ENTRY *entry;
    if (!key_id) return -1;

    entry = (NEB_KEY_ENTRY *)neb_key_table_lookup(key_id);
    if (!entry) return -1;

    entry->enabled = 1;
    audit_log(NEB_AUDIT_KEY_ENABLED, key_id, 0);
    return 0;
}

/* ================================================================
 * Lookup
 * ================================================================ */

const NEB_KEY_ENTRY *neb_key_table_lookup(const uint8_t key_id[NEB_KEY_ID_SIZE])
{
    int i;
    if (!key_id) return NULL;

    for (i = 0; i < g_key_count; i++) {
        if (key_id_match(g_trusted_keys[i].key_id, key_id)) {
            return &g_trusted_keys[i];
        }
    }
    return NULL;
}

/* ================================================================
 * Revocation Check
 * ================================================================ */

int neb_key_table_is_revoked(const uint8_t key_id[NEB_KEY_ID_SIZE])
{
    if (!key_id) return 0;
    return is_revoked_id(key_id);
}

/* ================================================================
 * Count / Get by index
 * ================================================================ */

int neb_key_table_count(void)
{
    return g_key_count;
}

const NEB_KEY_ENTRY *neb_key_table_get(int index)
{
    if (index < 0 || index >= g_key_count) return NULL;
    return &g_trusted_keys[index];
}

int neb_key_table_revoked_count(void)
{
    return g_revoked_count;
}

int neb_key_table_get_revoked_ids(uint8_t revoked_ids_out[][NEB_KEY_ID_SIZE])
{
    int n, i;
    if (!revoked_ids_out) return 0;

    n = g_revoked_count;
    if (n > NEB_MAX_REVOKED_KEYS) n = NEB_MAX_REVOKED_KEYS;

    for (i = 0; i < n; i++) {
        memcpy(revoked_ids_out[i], g_revoked_ids[i], NEB_KEY_ID_SIZE);
    }
    return n;
}

/* ================================================================
 * Rotation
 * ================================================================ */

int neb_key_table_rotate(
    const uint8_t old_key_id[NEB_KEY_ID_SIZE],
    const uint8_t new_pubkey[32],
    uint16_t new_key_version,
    uint64_t expires_at)
{
    int rc;
    if (!old_key_id || !new_pubkey) return -1;

    /* Add the new key first (so we don't lose trust) */
    rc = neb_key_table_add(new_pubkey, new_key_version, 0, expires_at,
                           NEB_KEY_POLICY_SIGNING | NEB_KEY_POLICY_VERIFYING);
    if (rc != 0) return -1;

    /* Revoke old key */
    rc = neb_key_table_revoke(old_key_id, NEB_REVOK_KEY_ROTATED);
    if (rc != 0) return -1;

    audit_log(NEB_AUDIT_KEY_ROTATED, old_key_id, new_key_version);
    return 0;
}

/* ================================================================
 * Validity Check
 * ================================================================ */

int neb_key_table_is_valid_signer(
    const uint8_t key_id[NEB_KEY_ID_SIZE],
    uint64_t current_time)
{
    const NEB_KEY_ENTRY *entry;
    if (!key_id) return 0;

    entry = neb_key_table_lookup(key_id);
    if (!entry) return 0;
    if (!entry->enabled) return 0;
    if (entry->revoked) return 0;
    if (entry->expires_at != 0 && current_time > entry->expires_at) return 0;

    return 1;
}

/* ================================================================
 * Audit Trail
 * ================================================================ */

int neb_key_table_get_audit(NEB_AUDIT_ENTRY *entries_out, int max_entries)
{
    int n, i, src;
    if (!entries_out || max_entries <= 0) return 0;

    n = g_audit_count;
    if (n > max_entries) n = max_entries;

    /* Copy newest-first */
    for (i = 0; i < n; i++) {
        src = (g_audit_count - 1 - i);
        if (src < 0) src += NEB_MAX_AUDIT_ENTRIES;
        memcpy(&entries_out[i], &g_audit[src], sizeof(NEB_AUDIT_ENTRY));
    }
    return n;
}

/* ================================================================
 * Export / Import
 *
 * Binary layout (little-endian):
 *   [4]  magic     "NKT\0"
 *   [1]  version   NEB_KEY_TABLE_VERSION
 *   [1]  key_count
 *   [1]  revoked_count
 *   [1]  audit_count
 *   [key_count  * sizeof(NEB_KEY_ENTRY)]  keys
 *   [revoked_count * 8]                   revoked IDs
 *   [audit_count  * sizeof(NEB_AUDIT_ENTRY)]  audit entries
 * ================================================================ */

#define NKT_MAGIC  0x00544B4E  /* "NKT\0" little-endian */

int neb_key_table_export(uint8_t *out, size_t max_size)
{
    size_t needed;
    size_t off;
    uint8_t hdr[8];
    int i;

    needed = 8
           + (size_t)g_key_count    * sizeof(NEB_KEY_ENTRY)
           + (size_t)g_revoked_count * NEB_KEY_ID_SIZE
           + (size_t)g_audit_count  * sizeof(NEB_AUDIT_ENTRY);

    if (!out || max_size < needed) return -1;

    off = 0;

    /* Header */
    uint32_t magic = NKT_MAGIC;
    memcpy(hdr, &magic, 4);
    hdr[4] = NEB_KEY_TABLE_VERSION;
    hdr[5] = (uint8_t)g_key_count;
    hdr[6] = (uint8_t)g_revoked_count;
    hdr[7] = (uint8_t)g_audit_count;
    memcpy(out + off, hdr, 8);
    off += 8;

    /* Keys */
    for (i = 0; i < g_key_count; i++) {
        memcpy(out + off, &g_trusted_keys[i], sizeof(NEB_KEY_ENTRY));
        off += sizeof(NEB_KEY_ENTRY);
    }

    /* Revoked IDs */
    for (i = 0; i < g_revoked_count; i++) {
        memcpy(out + off, g_revoked_ids[i], NEB_KEY_ID_SIZE);
        off += NEB_KEY_ID_SIZE;
    }

    /* Audit entries */
    for (i = 0; i < g_audit_count; i++) {
        memcpy(out + off, &g_audit[i], sizeof(NEB_AUDIT_ENTRY));
        off += sizeof(NEB_AUDIT_ENTRY);
    }

    return (int)off;
}

int neb_key_table_import(const uint8_t *data, size_t data_size)
{
    size_t off;
    uint32_t magic;
    uint8_t version;
    int nk, nr, na;
    int i, j;

    if (!data || data_size < 8) return -1;

    off = 0;

    memcpy(&magic, data + off, 4);
    off += 4;
    if (magic != NKT_MAGIC) return -1;

    version = data[off++];
    if (version != NEB_KEY_TABLE_VERSION) return -1;

    nk = data[off++];
    nr = data[off++];
    na = data[off++];

    /* Bounds check */
    if (nk < 0 || nk > NEB_MAX_TRUSTED_KEYS) return -1;
    if (nr < 0 || nr > NEB_MAX_REVOKED_KEYS) return -1;
    if (na < 0 || na > NEB_MAX_AUDIT_ENTRIES) return -1;

    {
        size_t need = (size_t)nk * sizeof(NEB_KEY_ENTRY)
                    + (size_t)nr * NEB_KEY_ID_SIZE
                    + (size_t)na * sizeof(NEB_AUDIT_ENTRY);
        if (data_size - off < need) return -1;
    }

    /* Clear current state before importing */
    neb_key_table_init();

    /* Keys */
    for (i = 0; i < nk; i++) {
        memcpy(&g_trusted_keys[i], data + off, sizeof(NEB_KEY_ENTRY));
        off += sizeof(NEB_KEY_ENTRY);

        /* Validate public key is not all zeros */
        int all_zero = 1;
        for (j = 0; j < 32; j++) {
            if (g_trusted_keys[i].pubkey[j] != 0) { all_zero = 0; break; }
        }
        if (all_zero) return -1;
    }
    g_key_count = nk;

    /* Revoked IDs */
    for (i = 0; i < nr; i++) {
        memcpy(g_revoked_ids[i], data + off, NEB_KEY_ID_SIZE);
        off += NEB_KEY_ID_SIZE;
    }
    g_revoked_count = nr;

    /* Audit entries */
    for (i = 0; i < na; i++) {
        memcpy(&g_audit[i], data + off, sizeof(NEB_AUDIT_ENTRY));
        off += sizeof(NEB_AUDIT_ENTRY);
    }
    g_audit_count = na;

    return 0;
}
