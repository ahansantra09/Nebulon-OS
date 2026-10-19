/*
 * vtpm.h - Nebulon software Virtual TPM (host-side emulator).
 *
 * HONEST SCOPING (also printed by the tool on every status call):
 *
 *   This is a SOFTWARE emulator, not a hardware TPM.  Keys live as
 *   ordinary files in a private state directory; anyone who can read
 *   or replace those files (host administrator, backup agent, malware
 *   with file access) defeats it completely.  It provides no
 *   attestation or secret protection against a host attacker, and it
 *   does NOT modify, extend or hook the boot chain in any way - it
 *   is a standalone host tool.
 *
 * What it does provide: persistent named keys (signing / storage /
 * wrapping) in an isolated state directory with restrictive
 * permissions, duplicate-name rejection, fail-safe behaviour on a
 * corrupted store, and an explicit wrap/unwrap round-trip check for
 * wrapped storage keys.
 *
 * Key types:
 *   signing  Ed25519, PKCS#8 PEM pair (matches the boot key-management
 *            PEM encoding convention), 0600 private + 0644 public
 *   storage  AES-256 key material (32 raw bytes), optionally wrapped
 *            under a wrapping key
 *   wrapping KWK ("key-wrapping key"): AES-256 material used to wrap
 *            storage keys.  Wrap = KEK derived via HKDF-SHA256 from
 *            the KWK, then AES-256-GCM over the storage key material
 *            (magic "VTWP", version, nonce, tag, ciphertext).
 *
 * key_id convention (same as the rest of the repository): first 8
 * bytes of SHA-256 of the public key DER (signing) or of the key
 * material (storage/wrapping), hex-encoded.  A fingerprint only -
 * never the material itself.
 */

#ifndef NEB_VTPM_H
#define NEB_VTPM_H

#include <stddef.h>
#include <stdint.h>

#define VTPM_TOOL_VERSION "1.0.0"

#define VTPM_MAX_NAME    64
#define VTPM_KEY_ID_HEX  17   /* 16 hex chars + NUL  */
#define VTPM_CREATED_MAX 32

/* Wrap blob: "VTWP" | u32le version | nonce[12] | tag[16] | ct[32] */
#define VTPM_WRAP_MAGIC   "VTWP"
#define VTPM_WRAP_VERSION 1u
#define VTPM_WRAP_SIZE    (4u + 4u + 12u + 16u + 32u)

typedef enum
{
    VTPM_KEY_SIGNING  = 0,
    VTPM_KEY_STORAGE  = 1,
    VTPM_KEY_WRAPPING = 2
} VTPM_KEY_TYPE;

typedef struct
{
    char          name[VTPM_MAX_NAME + 1];
    VTPM_KEY_TYPE type;
    char          key_id[VTPM_KEY_ID_HEX];
    char          created[VTPM_CREATED_MAX];
    int           wrapped;                 /* storage wrapped under KWK */
    char          wrap_key[VTPM_MAX_NAME + 1]; /* "-" when not wrapped  */
} VTPM_KEY;

/* State directory: env NEB_VTPM_DIR, default ./TPM/virtual. */
const char *vtpm_state_dir_default(void);

const char *vtpm_key_type_name(VTPM_KEY_TYPE t);
/* Accepts "signing"/"storage"/"wrapping".  Returns 0, or -1 for an
 * unknown/missing token (caller prints usage). */
int vtpm_key_type_parse(const char *s, VTPM_KEY_TYPE *out);

/* Key names: [A-Za-z0-9._-]{1,64}, no leading dot (avoids hidden
 * files and any path trickery). */
int vtpm_validate_name(const char *name, char *err, size_t errsz);

/* Create <dir> and <dir>/keys with mode 0700 if missing.  Fails with
 * a clear error when the path cannot be created (e.g. a regular file
 * is in the way).  0 = usable. */
int vtpm_state_open(const char *dir, char *err, size_t errsz);

/* Store health: index parses, files referenced by the index exist,
 * permissions are not wider than 0700 (dir) / 0600 (private keys).
 * 0 = healthy, -1 = unusable (err explains; caller must fail safe). */
int vtpm_check_store(const char *dir, char *err, size_t errsz);

/* Enumerate keys (index order).  Returns count or -1 (err explains;
 * a corrupt index is an error, never a partial list). */
int vtpm_list_keys(const char *dir, VTPM_KEY *out, int max,
                   char *err, size_t errsz);

/* Add a key.  Duplicate names are rejected without touching the
 * store.  wrap_kwk (optional, storage keys only) names an existing
 * wrapping key; when given, the material is wrapped (AES-256-GCM,
 * KEK = HKDF-SHA256(kwk, salt, info=name)) and stored as a .wrap
 * blob instead of a raw .key file.
 * out_info (optional) receives the created record.  0 = success. */
int vtpm_add_key(const char *dir, const char *name, VTPM_KEY_TYPE type,
                 const char *wrap_kwk, VTPM_KEY *out_info,
                 char *err, size_t errsz);

/* Verify that a wrapped storage key unwraps under the named wrapping
 * key: authenticated decrypt (GCM tag check) plus a deterministic
 * re-wrap comparison.  Prints nothing; reports success or a clear
 * failure (wrong KWK / corrupted blob).  Key material is never
 * returned.  0 = verified. */
int vtpm_unwrap_verify(const char *dir, const char *name,
                       const char *kwk_name, char *err, size_t errsz);

#endif /* NEB_VTPM_H */
