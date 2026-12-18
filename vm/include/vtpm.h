/*
 * ============================================================
 * Nebulon VM - software Virtual TPM (host-side emulator)
 *
 * File:
 * vm/include/vtpm.h
 *
 * HONEST SCOPING (also printed by the tool on verify/help):
 *
 *   This is a SOFTWARE emulator, not a hardware TPM.  Keys live as
 *   ordinary files in a private state directory; anyone who can read
 *   or replace those files (host administrator, backup agent, malware
 *   with file access) defeats it completely.  It provides no
 *   attestation or secret protection against a host attacker, and it
 *   does NOT modify, extend or hook the boot chain in any way - it
 *   is a standalone host tool.
 *
 * What it does provide: a deliberately tiny named-key store -
 *
 *   key add <name>     create one Ed25519 key pair
 *   key list           list keys
 *   key remove <name>  delete a key and its files
 *   verify             whole-store health check (permissions + index)
 *
 * One key type only (Ed25519 PEM pair), no wrapping/unwrapping
 * crypto, no key hierarchy.  Guarantees: duplicate-name rejection,
 * fail-safe behaviour on a corrupted store, restrictive permissions
 * (0700/0600), and no key material in any output.
 *
 * key_id convention (same as the rest of the repository): first 8
 * bytes of SHA-256 of the public key DER, hex-encoded - a
 * fingerprint only, never the material itself.
 *
 * State layout (dir and keys/ at 0700):
 *
 *   <dir>/index                one record per key: name|key_id|created
 *   <dir>/keys/<name>.priv.pem private key (0600)
 *   <dir>/keys/<name>.pub.pem  public key  (0644)
 */

#ifndef NEB_VTPM_H
#define NEB_VTPM_H

#include <stddef.h>
#include <stdint.h>

#define VTPM_TOOL_VERSION "1.0.0"

#define VTPM_MAX_NAME    64
#define VTPM_KEY_ID_HEX  17   /* 16 hex chars + NUL  */
#define VTPM_CREATED_MAX 32

/* One key record (no material - key_id is a SHA-256 fingerprint). */
typedef struct
{
    char name[VTPM_MAX_NAME + 1];
    char key_id[VTPM_KEY_ID_HEX];
    char created[VTPM_CREATED_MAX];
} VTPM_KEY;

/* State directory: env NEB_VTPM_DIR, default ./vm/tpm-state. */
const char *vtpm_state_dir_default(void);

/* Key names: [A-Za-z0-9._-]{1,64}, no leading dot (avoids hidden
 * files and any path trickery). */
int vtpm_validate_name(const char *name, char *err, size_t errsz);

/* Create <dir> and <dir>/keys with mode 0700 if missing.  Fails with
 * a clear error when the path cannot be created (e.g. a regular file
 * is in the way).  0 = usable. */
int vtpm_state_open(const char *dir, char *err, size_t errsz);

/* Store health: index parses, files referenced by the index exist,
 * permissions are not wider than 0700 (dirs) / 0600 (index, private
 * keys).  0 = healthy, -1 = unusable (err explains; caller must fail
 * safe). */
int vtpm_check_store(const char *dir, char *err, size_t errsz);

/* Enumerate keys (index order).  Returns count or -1 (err explains;
 * a corrupt index is an error, never a partial list).  Does not
 * create the store. */
int vtpm_list_keys(const char *dir, VTPM_KEY *out, int max,
                   char *err, size_t errsz);

/* Add a key: generates an Ed25519 pair, writes the 0600 private and
 * 0644 public PEM files, then appends the index record atomically.
 * Duplicate names are rejected without touching the store; a failed
 * index write rolls the key files back.  out_info (optional)
 * receives the created record.  0 = success. */
int vtpm_add_key(const char *dir, const char *name, VTPM_KEY *out_info,
                 char *err, size_t errsz);

/* Remove a key: the index record is rewritten first (a crash can
 * only leave harmless orphan key files, never an index entry whose
 * files are gone), then the key files are unlinked.  Unknown names
 * and invalid names are rejected without touching the store. */
int vtpm_remove_key(const char *dir, const char *name,
                    char *err, size_t errsz);

#endif /* NEB_VTPM_H */
