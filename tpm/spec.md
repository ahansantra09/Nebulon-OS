# Nebulon Virtual TPM (software emulator) — Specification

Module: `tpm/` · Tool: `tools/tpm.virtual` · Language: C17 (host-only)

## 1. What this is (and is not)

`tpm.virtual` is a **software emulator** of a small subset of TPM-like
key management. It is **not** hardware, and the tool says so on every
`status` invocation and in its help text:

- Keys are ordinary files in a private host directory. Anyone with
  file access (host administrator, backup agent, malware) can read or
  replace them.
- There is **no** attestation, **no** protection against a host
  attacker, and **no** secrecy beyond file permissions.
- It does **not** modify, extend or hook the boot chain; it is a
  standalone host tool and never touches the firmware, the kernel, or
  the VM disk image's boot content.

What it *does* provide:

| Property | How |
|---|---|
| Persistent named keys | text index + per-key files, atomic writes (tmp + rename) |
| Isolated state dir | `0700` directory + `0700` `keys/` subdir |
| Restrictive file modes | private material `0600`; public keys `0644` |
| Duplicate-name rejection | index scan before any write; nothing is written on rejection |
| Fail-safe on corruption | unparseable index ⇒ every operation fails with a clear error; no partial writes, no partial listings |
| Wrap/unwrap verification | authenticated AES-256-GCM round-trip check, output-free |
| No secrets in output | key material is never printed; only names, types, SHA-256 fingerprints and timestamps |

## 2. Key types

| Type | Material | Files |
|---|---|---|
| `signing` | Ed25519 (PKCS#8 PEM pair, same encoding convention as `boot/key-management/security/common/tools/pem.c`) | `<name>.priv.pem` (0600), `<name>.pub.pem` (0644) |
| `storage` | AES-256 key, 32 raw bytes | `<name>.key` (0600) — or `<name>.wrap` when wrapped |
| `wrapping` | KWK ("key-wrapping key"), AES-256, 32 raw bytes | `<name>.key` (0600) |

Key names: `[A-Za-z0-9._-]{1,64}`, no leading dot (no hidden files, no
path trickery — `/` and `..` are rejected by construction).

`key_id` (the fingerprint shown everywhere) follows the repository
convention: first 8 bytes of SHA-256 of the SubjectPublicKeyInfo DER
(signing) or of the key material (storage/wrapping), hex-encoded to
16 characters. It is a hash, not material.

## 3. Wrap format (storage keys under a KWK)

```
KEK       = HKDF-SHA256( IKM  = kwk material (32 B),
                         salt = "neb-vtpm-wrap-v1",
                         info = <storage key name> )
blob      = "VTWP" | u32le version(1) | nonce[12] | tag[16] | ct[32]
ct, tag   = AES-256-GCM(KEK, nonce, storage key material)
```

- Per-destination KEK: the HKDF `info` binds the KEK to the wrapped
  key's name; different KWK materials yield different KEKs.
- Nonce: 12 random bytes per wrap (`RAND_bytes`).
- `unwrap key <name> <kwk>` verifies the round-trip in two steps:
  authenticated decrypt (GCM tag check — fails for wrong KWK or
  corrupted blob) and a deterministic re-wrap with the stored nonce
  that must reproduce the stored ciphertext and tag exactly. Neither
  step prints any material.

## 4. State layout

```
<state dir>/index          name|type|key_id|created|wrapped|wrapkey   (0600)
<state dir>/keys/                                                        (0700)
<state dir>/keys/<name>.priv.pem   signing private                     (0600)
<state dir>/keys/<name>.pub.pem    signing public                      (0644)
<state dir>/keys/<name>.key        storage/wrapping material, 32 B     (0600)
<state dir>/keys/<name>.wrap       wrapped storage key, 68 B VTWP blob (0600)
```

State directory: env `NEB_VTPM_DIR`, default `./TPM/virtual`.

Index rules (all enforced on load; any violation ⇒ "state corrupt"):

- exactly 6 `|`-separated fields per line;
- type ∈ {signing, storage, wrapping};
- key_id exactly 16 hex characters;
- wrapped ∈ {0, 1}; wrapped=1 requires a storage key and a valid
  wrap-key name;
- names re-validated against the character rules.

## 5. Commands

```
tpm.virtual status
tpm.virtual add key <name> <signing|storage|wrapping> [--wrap <kwk-name>]
tpm.virtual list key
tpm.virtual unwrap key <name> <kwk-name>
tpm.virtual help
```

- `status` — disclaimer banner, state dir + mode, health (healthy /
  UNHEALTHY with reason), key counts and table. Exit 0 healthy or
  empty, 1 unhealthy.
- `add key` — duplicate names rejected without touching the store.
  `--wrap` is accepted only for storage keys and requires an existing
  wrapping-type key; the wrapped blob replaces the raw `.key` file.
  Missing arguments ⇒ usage, exit 1.
- `list key` — names, types, fingerprints, wrapped-by, timestamps.
  A corrupt store yields an error, never a partial list.
- `unwrap key` — verification only (see §3); exit 0 verified, 1 with a
  precise reason (unknown key, not wrapped, wrong KWK recorded,
  unknown/wrong-type KWK, tag mismatch, truncated blob).

## 6. Honest guarantees and limits

Guaranteed:

- Rejected operations write nothing (duplicate names, validation
  failures, corrupt stores, uncreatable state paths).
- Corrupted stores fail closed: clear error, no guessing, no silent
  repair, no partial inventory.
- Key material never appears in any output stream (test-verified by
  scanning all tool output against the actual file bytes).
- Permissions are created restrictive (0700/0600) and *checked*: too
  wide ⇒ `status` fails with the exact reason.
- The boot chain and the VM image are untouched by this module.

Explicitly **not** guaranteed:

- No protection against a host attacker (root or malware with file
  access wins completely — they can replace keys, the index, or the
  tool itself).
- No attestation, no sealing to platform state, no PCRs.
- No key hierarchy (EK/SRK/Shelf), no NV indexes, no HMAC sessions,
  no protected export — this is a named-key store with one wrap
  layer, nothing more.
- No protection against power-loss mid-add beyond atomic file
  replaces: an interrupted `add` either leaves no trace or leaves the
  new key present with its index record; there is no delete command,
  so no half-deleted states exist.

## 7. Build and tests

```
make -C tpm tools    # build/tools/tpm.virtual
make -C tpm test     # builds + runs tests/test_tpm_virtual (also copied
                     # into tests/)
make -C tpm install  # installs tools/tpm.virtual into the repo tools/
```

Flags: `-std=c17 -Wall -Wextra -Werror -O2 -D_POSIX_C_SOURCE=200809L`,
links `-lcrypto` (OpenSSL 3.x; HKDF accessor name aliased for
1.1.1-era headers).

`tpm/tests/test_tpm_virtual.c` (116 checks) runs entirely against
temporary directories under `/tmp/opencode` via `NEB_VTPM_DIR`; it
never touches the repository's `TPM/` or the boot chain. Coverage:
status wording (software / NOT hardware / boot-chain / host-attacker
disclaimers), file modes (0700/0600/0644), duplicate rejection with
no-write proof, name/type validation, wrap blob format (magic, size),
unwrap round-trip incl. corrupted-tag / truncated-blob / corrupted-KWK
failures, `--wrap` argument validation, no-secrets-in-output scan,
corrupt-index fail-safe (status/list/add), missing-key-file detection,
permission-widening reports, uncreatable state path (file in the way),
persistence across processes, default-directory behaviour, and the
CLI surface (usage, unknown commands).

Known limitation of the tests: permission *enforcement* (that a
non-root attacker cannot actually read 0600 files) is not testable in
a root test environment — only the *reporting* of wrong modes is
exercised.
