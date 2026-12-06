# Nebulon Binary File Formats — Full Specification v7.1


> **Implementation alignment note (2026-12-06):** This document remains the binary-format reference. Current boot flow, trust policy, key-management paths, build order and deployment status are maintained in `boot/README.md`, `boot/Boot-flow.md`, `boot/guidelines.md` and `boot/SECURITY-HARDENING-PLAN.md`. Shared cryptographic source is under `security/crypto/`; key-management source is under `security/key-management/`. Current runtime policy requires encrypted NBEN containers for Stage-2 and NBM; plaintext fallback is rejected. The convenience deploy targets currently copy plaintext outputs and are not secure deployment paths.

> **Nebulon Engineering Standard**  
> **Classification: INTERNAL**  
> **Version: 7.1**  
> **Date: 2026-10-16**

This document specifies the on-disk binary formats for all five Nebulon core
file types: **NBM**, **NBT**, **NCFG**, **NBA**, and **NVTX**. It is the single
source of truth for serialization, parsing, and security validation.

---

## Table of Contents

1. [Conventions](#1-conventions)
2. [Security Architecture](#2-security-architecture)
3. [NBM — Nebulon Boot Module](#3-nbm--nebulon-boot-module)
4. [NBT — Nebulon Boot Table](#4-nbt--nebulon-boot-table)
5. [NCFG — Nebulon Configuration](#5-ncfg--nebulon-configuration)
6. [NBA — Nebulon Boot Animation](#6-nba--nebulon-boot-animation)
7. [NVTX — Nebulon Event Log](#7-nvtx--nebulon-event-log)
8. [Encryption Layer](#8-encryption-layer)
9. [Boot Chain Integration](#9-boot-chain-integration)
10. [Error Codes](#10-error-codes)
11. [Tools](#11-tools)

---

## 1. Conventions

| Term | Meaning |
|------|---------|
| **LE** | Little-endian byte order |
| **B** | Bytes |
| **§** | Section reference |
| **Pad** | Zero-filled padding bytes |
| **Aligned to N** | Padded to next N-byte boundary |

All multi-byte integers are **little-endian** unless noted otherwise.
All offsets are **absolute from byte 0** of the file.
All structures are **packed** (no compiler padding) — use `#pragma pack(push, 1)`.

---

## 2. Security Architecture

### 2.1 NEB_SIG_BLOCK (Shared Signature Block)

All four formats use the same 160-byte signature block, appended at the
end of the file. This block is produced by the `sign` tool and verified
by `neb_verify_*()` at boot time.

```
+---------------------------+
| NEB_SIG_BLOCK             |  160 bytes
+---------------------------+
```

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | algorithm | `3` = Ed25519, `4` = ECDSA P-384 |
| 0x04 | 2 | key_version | Key rotation version |
| 0x06 | 2 | security_version | Anti-rollback monotonic counter |
| 0x08 | 8 | key_id | `SHA-256(pubkey)[0..7]` |
| 0x10 | 8 | timestamp | Signing time (unix epoch) |
| 0x18 | 8 | expiration | Signature expiry (0 = no expiry) |
| 0x20 | 32 | data_hash | `SHA-256(signed_data)` |
| 0x40 | 64 | signature | Ed25519 / ECDSA P-384 signature |
| 0x80 | 2 | flags | Bit flags |
| 0x82 | 2 | reserved | Zero |
| 0x84 | 24 | reserved2 | Zero |
| 0x9C | 4 | commit_marker | `0x4E454253` ("NEBS") |

**Signature covers:** `SHA-256(algorithm ‖ key_version ‖ security_version ‖ key_id ‖ timestamp ‖ expiration ‖ flags ‖ data_hash)`

**Verification equation (Ed25519):**
```
pack(-[h]A + [s]B) == R
where h = SHA-512(R ‖ pubkey ‖ metadata_hash)
```

### 2.2 Signature Flags

| Bit | Name | Description |
|-----|------|-------------|
| 1 | REVOKED | Key has been revoked |

### 2.3 Anti-Rollback

`security_version` is a monotonic 16-bit counter. Verification rejects
any file whose `security_version` is below the `min_security_version`
passed to `neb_verify_signature()`.

### 2.4 Encryption

NBM and nebuloader.efi files can be encrypted with AES-256-GCM
(§8). Encryption is applied **after** signing — the signature block
is inside the encrypted payload.

---

## 3. NBM — Nebulon Boot Module

**Purpose:** Self-contained executable binary loaded during UEFI boot.  
**Versions:** v1.0 – v1.1 (this document)  
**Magic:** `0x304D424E` ("NBM0")

> **v1.1 changes:** the header grew to 256 B, `NBM_SECTION` is
> 112 B, every image carries a strict CRC-64, and `NBM_FLAG_SIGNED`
> now requires a real Ed25519 internal signature. See §3.12 and §3.15.

### 3.1 File Layout

```
Offset    Structure
────────  ──────────────────────────────────
0x0000    NBM_HEADER                    (256 B)
          Section Table                (N×112 B)
          Relocation Table             (M×24 B)
          Import Table (optional)      (I×144 B)
          Export Table (optional)      (E×72 B)
          Metadata (optional)          (512 B)
          Signature (optional)         (520 B)
          ── alignment 4096 ──
          Section Data[0..N-1]
          ── alignment 4096 ──
          NEB_SIG_BLOCK                 (160 B, appended by sign tool)
```

The **Metadata** and **Signature** blocks are each described by a
section-table entry of type `NBM_SECTION_METADATA` /
`NBM_SECTION_SIGNATURE` whose `file_offset` points at the block.
The loader locates the signature through that entry rather than
recomputing an offset.

### 3.2 NBM_HEADER (256 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `0x304D424E` |
| 0x04 | 2 | version_major | `2` |
| 0x06 | 2 | version_minor | `3` |
| 0x08 | 2 | architecture | `1` = x86_64 |
| 0x0A | 2 | module_type | 1=BOOT 2=DRIVER 3=LIBRARY |
| 0x0C | 4 | flags | Module flags (§3.7) |
| 0x10 | 8 | image_size | Total file size in bytes |
| 0x18 | 8 | entry_point | Offset to `nbm_main()` |
| 0x20 | 8 | preferred_base | Preferred virtual load address |
| 0x28 | 4 | section_count | ≤ 64 |
| 0x2C | 4 | relocation_count | ≤ 65535 |
| 0x30 | 8 | section_table_offset | Byte offset to section table |
| 0x38 | 8 | relocation_table_offset | Byte offset to relocation table |
| 0x40 | 8 | import_table_offset | 0 if no imports |
| 0x48 | 8 | export_table_offset | 0 if no exports |
| 0x50 | 4 | import_count | Number of import entries |
| 0x54 | 4 | export_count | Number of export entries |
| 0x58 | 8 | checksum | CRC-64 over the canonical region (§3.15) |
| 0x60 | 16 | module_id | UUID (NBM_UUID) |
| 0x70 | 64 | reserved | Zero-filled |
| 0xB0 | 64 | reserved2 | Zero-filled |
| 0xF0 | 16 | reserved3 | Zero-filled |

**Total header: 256 bytes** (aligned to 0x100)

> **`module_type` values** are `1=BOOT`, `2=DRIVER`, `3=LIBRARY`, with `1`
> (BOOT) as the `mknbm` default. There is deliberately **no `kernel` value**:
> NBM is the *boot loader* module format, while the kernel is the separate
> `nbkrnl.nkrn` format built by `mknkrn`. `mknbm --module-type kernel` is
> rejected. See `boot/nbm/spec.md` (§1.13).

### 3.3 NBM_SECTION (112 bytes each)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 64 | name | Section name (null-padded) |
| 0x40 | 4 | type | Section type (§3.8) |
| 0x44 | 4 | flags | Section flags (§3.9) |
| 0x48 | 8 | file_offset | Byte offset to section data |
| 0x50 | 8 | virtual_address | VA at load time |
| 0x58 | 8 | file_size | Size in file |
| 0x60 | 8 | memory_size | Size in memory (≥ file_size) |
| 0x68 | 8 | alignment | Section alignment |

### 3.4 NBM_RELOCATION (24 bytes each)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 8 | offset | Offset within section to patch |
| 0x08 | 8 | addend | Addend value |
| 0x10 | 4 | type | Relocation type (§3.10) |
| 0x14 | 4 | section | Target section index |

### 3.5 NBM_IMPORT (144 bytes each)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 64 | library | Library name (null-padded) |
| 0x40 | 64 | symbol | Symbol name (null-padded) |
| 0x80 | 8 | patch_offset | Offset to patch in image |
| 0x88 | 8 | address | Resolved at load time |

### 3.6 NBM_EXPORT (72 bytes each)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 64 | symbol | Symbol name (null-padded) |
| 0x40 | 8 | address | Virtual address of symbol |

### 3.7 Module Flags

| Bit | Name | Description |
|-----|------|-------------|
| 0 | RELOCATABLE | Position-independent code |
| 1 | SIGNED | Module has internal signature |
| 2 | DEBUG | Contains debug info |
| 3 | COMPRESSED | Section data is compressed |
| 4 | STRIPPED | Debug info stripped |

### 3.8 Section Types

| Value | Name | Description |
|-------|------|-------------|
| 0 | NULL | Unused |
| 1 | TEXT | Executable code |
| 2 | RODATA | Read-only data |
| 3 | DATA | Initialized writable data |
| 4 | BSS | Uninitialized data (zero-filled) |
| 5 | RELOCATION | Relocation entries |
| 6 | IMPORT | Import descriptors |
| 7 | EXPORT | Export descriptors |
| 8 | METADATA | Module metadata |
| 9 | SIGNATURE | Internal signature block |

### 3.9 Section Flags

| Bit | Name | Description |
|-----|------|-------------|
| 0 | READ | Readable |
| 1 | WRITE | Writable |
| 2 | EXECUTE | Executable |
| 3 | ALLOCATE | Allocate in memory |
| 4 | DISCARD | Discard after loading |

### 3.10 Relocation Types

| Value | Name | Size | Description |
|-------|------|------|-------------|
| 0 | NONE | — | No relocation |
| 1 | ABSOLUTE64 | 8B | 64-bit absolute virtual address |
| 2 | RELATIVE64 | 8B | 64-bit offset from base |
| 3 | RELATIVE32 | 4B | 32-bit offset from base |
| 4 | POINTER | 8B | Pointer-sized (image_base relative) |

### 3.11 NBM_METADATA (512 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 64 | module_name | Human-readable name |
| 0x40 | 32 | module_version | Version string |
| 0x60 | 64 | compiler | Compiler identification |
| 0xA0 | 32 | build_date | `YYYY-MM-DD` |
| 0xC0 | 32 | build_time | `HH:MM:SS` |
| 0xE0 | 32 | target_os | Target OS string |
| 0x100 | 256 | reserved | Future use |

### 3.12 NBM_SIGNATURE (520 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | algorithm | 0=NONE 1=SHA256 2=SHA512 3=ED25519 4=RSA4096 |
| 0x04 | 4 | signature_size | Bytes used in signature[] |
| 0x08 | 512 | signature | Raw signature data |

For `algorithm = 3` (Ed25519) — the only algorithm the loader
accepts — `signature_size` is 64 and `signature[0..63]` holds
`R ‖ S`. The remaining 448 bytes are zero.

The signed message is the **SHA-256 of the canonical region**
(§3.15), not the raw region. See §3.15 for why.

### 3.13 Constraints

| Parameter | Limit |
|-----------|-------|
| Max sections | 64 |
| Max relocations | 65,535 |
| File alignment | 4096 B |
| Section alignment | 4096 B |
| Max module name | 63 chars |
| Max symbol name | 63 chars |

### 3.14 Runtime Context

```c
typedef struct {
    EFI_HANDLE       ImageHandle;     /* UEFI image handle */
    EFI_SYSTEM_TABLE *SystemTable;    /* UEFI system table */
    uint8_t          entry_id[16];    /* NBT entry GUID */
    CHAR16           ncfg_path[128];  /* NCFG file path */
    NVTX_LOG_FN      NvtxLog;         /* Event log callback */
    NVTX_LOGFAIL_FN  NvtxLogFail;     /* Failure log callback */
    NVTX_SHUTDOWN_FN NvtxShutdown;    /* Log flush callback */
} NBM_CONTEXT;
```

Entry point signature:
```c
typedef EFI_STATUS (*NBM_ENTRY_POINT)(NBM_CONTEXT *Context);
```

### 3.15 Checksum & Internal Signature (v1.1)

**Signed region.** Both integrity values cover the image described
by `NBM_HEADER.image_size`, i.e. everything **except** an
externally appended 160-byte `NEB_SIG_BLOCK`. The two mechanisms
are therefore independent: neither depends on the other's bytes.

**Canonical region.** The signature block lives *inside* that
region, and so does the checksum field. Hashing the signature into
the checksum would invalidate the checksum the instant the
signature is written. Both values are therefore computed over one
*canonical form* of the image, in which two fields read as zero:

```
[0, 0x58)  ‖ 8 zero bytes ‖ [0x60, SigOff+8)
          ‖ 512 zero bytes ‖ [SigOff+520, Region)
```

- the 8-byte checksum field at `0x58`, and
- `NBM_SIGNATURE.signature[]` (512 bytes at `SigOff+8`)

`algorithm` and `signature_size` at `SigOff..SigOff+8` stay
**covered**, so the algorithm cannot be swapped after signing.

**CRC-64** (polynomial `0x95AC3B5BC4724A02`, reflected,
init/final XOR `0xFFFFFFFFFFFFFFFF`) of the canonical region is
stored in `NBM_HEADER.checksum`. It is **always verified**; a zero
checksum field is corruption, never a bypass.

**Ed25519 signature.** `signature[0..63]` is
`Ed25519_sign(seed, SHA-256(canonical region))`, verified against
the boot chain's embedded public key.

**Sealing order** (mknbm):

1. set `NBM_FLAG_SIGNED`
2. initialise the `NBM_SIGNATURE` block
3. compute + store the CRC-64
4. sign the digest
5. *(host `sign` tool)* append the external `NEB_SIG_BLOCK`

**Fail-closed rule.** If `NBM_FLAG_SIGNED` is set and no trusted
public key has been installed on the handle, the loader rejects the
module (`NBM_ERROR_SIGNATURE`). A module that claims to be signed
must always be checkable.

---

## 4. NBT — Nebulon Boot Table

**Purpose:** Maps boot entry GUIDs to display names, NBM paths, and priorities.  
**Versions:** v2.1  
**Magic:** `0x5454424E` ("NBTT")

### 4.1 File Layout

```
Offset    Structure
────────  ──────────────────────────────────
0x0000    NBT_HEADER                     (72 B)
          NBT_METADATA                  (256 B)
          NBT_ENTRY[entry_count]        (N×352 B)
          String Table                  (variable)
          NBT_SECURITY                  (512 B)
          NEB_SIG_BLOCK                 (160 B, appended by nbt-sign)
```

`table_size` and the CRC-32 cover everything up to and including
NBT_SECURITY; the NEB_SIG_BLOCK trailer is **not** part of the table
(it sits outside `table_size`) and is checked by the loader with
`neb_verify_nbt()` against the embedded `NBT_TRUSTED_PUBKEY`.

### 4.2 NBT_HEADER (72 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `0x5454424E` |
| 0x04 | 2 | version_major | `2` |
| 0x06 | 2 | version_minor | `1` |
| 0x08 | 4 | header_size | `72` |
| 0x0C | 4 | entry_count | Number of boot entries (≤ 64) |
| 0x10 | 8 | table_size | Size of the table in bytes (excludes the signature trailer) |
| 0x18 | 8 | flags | File flags (§4.5) |
| 0x20 | 16 | file_uuid | File unique identifier |
| 0x30 | 8 | string_table_offset | Byte offset to string table |
| 0x38 | 4 | string_table_size | Size in bytes |
| 0x3C | 8 | reserved | Zero-filled |
| 0x44 | 4 | (padding) | Struct alignment padding, zero-filled (inside the 72 B) |

### 4.3 NBT_METADATA (256 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 8 | creation_time | Unix epoch (seconds) |
| 0x08 | 8 | modification_time | Unix epoch (seconds) |
| 0x10 | 4 | creator_id | Creator identifier |
| 0x14 | 2 | nbm_version_major | Minimum NBM version |
| 0x16 | 2 | nbm_version_minor | Minimum NBM version |
| 0x18 | 8 | required_features | Required feature bitfield |
| 0x20 | 224 | reserved | Zero-filled |

### 4.4 NBT_ENTRY (352 bytes each)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 16 | id | Entry GUID (NBT_GUID) |
| 0x10 | 4 | flags | Entry flags (§4.6) |
| 0x14 | 4 | priority | -1=recovery, 0=normal, 1=default |
| 0x18 | 4 | name_offset | Offset into string table |
| 0x1C | 4 | name_length | Name length in bytes |
| 0x20 | 4 | path_offset | NBM path offset into string table |
| 0x24 | 4 | path_length | Path length in bytes |
| 0x28 | 312 | reserved | Future extensions |

**Total: 352 bytes**

### 4.5 File Flags

| Bit | Name | Description |
|-----|------|-------------|
| 0 | SIGNED | File has valid NEB_SIG_BLOCK |
| 1 | ENCRYPTED | File content is encrypted |
| 2 | RECOVERY | Recovery-mode boot table |
| 3 | ENTERPRISE | Enterprise feature set |

### 4.6 Entry Flags

| Bit | Name | Description |
|-----|------|-------------|
| 0 | ACTIVE | Entry is active and bootable |
| 1 | DEFAULT | This is the default boot target |
| 2 | RECOVERY | Recovery entry |

### 4.7 NBT_SECURITY (512 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | checksum | CRC-32 over header+metadata+entries+strings |
| 0x04 | 256 | signature | Reserved (not produced or verified) |
| 0x104 | 252 | reserved | Zero-filled |

> **Signing:** Field integrity is the external NEB_SIG_BLOCK (§2.1)
> appended by `nbt-sign` and verified by the loader
> (`neb_verify_nbt()`) against `NBT_TRUSTED_PUBKEY` — the .nbt
> format's own Ed25519 pair, from
> `security/key-management/security/nbt/keys/`. The in-file signature
> field stays reserved.

### 4.8 String Table

Variable-size block storing all null-terminated strings referenced
by entries via `(offset, length)` pairs.

| Parameter | Limit |
|-----------|-------|
| Max total size | 4096 B |
| Encoding | ASCII (UTF-8 compatible) |

### 4.9 Constraints

| Parameter | Limit |
|-----------|-------|
| Max entries | 64 |
| Max string table | 4096 B |
| Header size | 72 B |
| Metadata size | 256 B |
| Security size | 512 B |
| Entry size | 352 B |

---

## 5. NCFG — Nebulon Configuration

**Purpose:** Key-value configuration with sections, mutable regions, and anti-rollback.  
**Versions:** v1.1  
**Magic:** `0x4647434E` ("NCFG")

### 5.1 File Layout

```
Offset    Structure
────────  ──────────────────────────────────
0x0000    NCFG_HEADER                    (64 B)
          NCFG_SECTION[section_count]    (N×16 B)
          NCFG_KEY[key_count]            (M×16 B)
          String Blob                    (variable)
          ── mutable_offset boundary ──
          NCFG_SECURITY                  (256 B)
          NEB_SIG_BLOCK                  (160 B, appended by sign tool)
```

### 5.2 Signed vs Mutable Regions

```
[0 ──────────────── mutable_offset)     SIGNED (Ed25519/ECDSA)
[mutable_offset ──── security_offset)   CRC32 only (mutable config)
[security_offset ─── EOF)               SECURITY BLOCK + SIGNATURE
```

`mutable_offset = 0` means the entire file before the security block
is signed. `mutable_offset > 0` enables runtime-writable config keys
in the mutable region.

### 5.3 NCFG_HEADER (64 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `0x4647434E` |
| 0x04 | 2 | version_major | `1` |
| 0x06 | 2 | version_minor | `1` |
| 0x08 | 4 | file_size | Total file size in bytes |
| 0x0C | 4 | section_count | ≤ 64 |
| 0x10 | 4 | key_count | Total keys across all sections |
| 0x14 | 4 | section_offset | Byte offset to section table |
| 0x18 | 4 | key_offset | Byte offset to key table |
| 0x1C | 4 | string_offset | Byte offset to string blob |
| 0x20 | 4 | string_size | Size of string blob |
| 0x24 | 4 | security_offset | Byte offset to NCFG_SECURITY |
| 0x28 | 4 | mutable_offset | Mutable region boundary (0 = all signed) |
| 0x2C | 4 | flags | File flags (§5.6) |
| 0x30 | 16 | reserved | Zero-filled |

### 5.4 NCFG_SECTION (16 bytes each)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | name_offset | Offset into string blob |
| 0x04 | 2 | name_length | Section name length |
| 0x06 | 2 | key_count | Keys in this section |
| 0x08 | 4 | key_start_index | Index of first key in global table |
| 0x0C | 4 | reserved | Zero-filled |

### 5.5 NCFG_KEY (16 bytes each)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | key_offset | Key name offset into string blob |
| 0x04 | 2 | key_length | Key name length |
| 0x06 | 2 | value_type | Value type (§5.7) |
| 0x08 | 4 | value_offset | Value offset into string blob |
| 0x0C | 2 | value_length | Value length |
| 0x0E | 2 | flags | Key flags (§5.8) |

### 5.6 File Flags

| Bit | Name | Description |
|-----|------|-------------|
| 0 | READONLY | File is read-only |
| 1 | ENCRYPTED | Reserved (NCFG is sign-only, never encrypted) |
| 2 | SIGNED | Set by `ncfg-sign` together with the `NEB_SIG_BLOCK` trailer |
| 3 | DEFAULT | Factory default configuration |

### 5.7 Value Types

| Value | Name | Description |
|-------|------|-------------|
| 0 | STRING | Null-terminated string |
| 1 | INTEGER | 64-bit signed integer |
| 2 | BOOLEAN | 0 or 1 |
| 3 | FLOAT | IEEE 754 double |
| 4 | HEX | Hex-encoded bytes |
| 5 | PATH | Filesystem path |

### 5.8 Key Flags

| Bit | Mask | Name | Description |
|-----|------|------|-------------|
| 0 | 0x0001 | REQUIRED | Key must be present |
| 1 | 0x0002 | MUTABLE | Key can be changed at runtime (`mkncfg --mutable`, enforced by `NcfgSetFailCount`) |
| 2 | 0x0004 | ENCRYPTED | Reserved (NCFG has no encryption) |

### 5.9 NCFG_SECURITY (256 bytes)

Reserved in-file signature fields (never populated - the external
`NEB_SIG_BLOCK` trailer at EOF is authoritative); its first 4 bytes
hold the file CRC-32.

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | checksum | CRC-32 over `[0 .. security_offset)` |
| 0x04 | 4 | signature_algorithm | Reserved |
| 0x08 | 64 | signature | Reserved |
| 0x48 | 8 | key_id | Reserved |
| 0x50 | 2 | security_version | Anti-rollback counter |
| 0x52 | 174 | reserved | Zero-filled |

### 5.10 Constraints

| Parameter | Limit |
|-----------|-------|
| Max sections | 64 |
| Max keys per section | 128 |
| Max total keys | 8192 |
| Max key name | 1023 B |
| Max value length | 1023 B |
| Max string blob | 256 KB |
| Header size | 64 B |
| Section size | 16 B |
| Key size | 16 B |
| Security size | 256 B |

---

## 6. NBA — Nebulon Boot Animation

**Purpose:** Fast UEFI boot-splash playback: versioned frame animations with
dirty-rectangle updates, RLE/DEFLATE compression, and fail-closed signature
verification.  
**Versions:** v2.0  
**Magic:** `0x3241424E` ("NBA2")

### 6.1 File Layout

```
Offset    Structure
────────  ──────────────────────────────────
0x0000    NBA_HEADER                     (48 B)
          NBA_INDEX_ENTRY[frame_count]   (N×16 B)
          Frame payloads                 (variable)
          NEB_SIG_BLOCK                  (160 B, appended by nba-sign)
```

Each frame payload:

```
uint16_t              rect_count
NBA_RECT_HEADER[rect_count]              (12 B each)
Pixel data                               (sum of data_size)
```

### 6.2 Signed Region

```
[0 ──────────────── total_size)          SIGNED (Ed25519)
[total_size ─────── total_size + 160)    NEB_SIG_BLOCK (appended by nba-sign)
```

NBA has no mutable region, no in-file signature state and no CRC: the
signed region is the whole image `[0..total_size)`. A signed file is
exactly `total_size + 160` bytes on disk; an unsigned file is
`total_size` bytes. `nba-sign` refuses images whose `header.total_size`
does not match the image length (tamper guard — an edited file must be
rebuilt, not re-signed), and `nebuloader.efi` verifies the trailer
before decoding a single frame; a failed check halts display with
`EFI_SECURITY_VIOLATION` (fail closed).

### 6.3 NBA_HEADER (48 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `0x3241424E` ("NBA2") |
| 0x04 | 2 | version_major | `2` |
| 0x06 | 2 | version_minor | `0` |
| 0x08 | 2 | width | Pixels, 1..8192 |
| 0x0A | 2 | height | Pixels, 1..8192 |
| 0x0C | 4 | frame_count | Number of index entries |
| 0x10 | 2 | fps | Playback rate |
| 0x12 | 1 | pixel_format | 0 = BGRA8888 (§6.6) |
| 0x13 | 1 | compression | 0 / 1 / 2 (§6.7) |
| 0x14 | 2 | keyframe_interval | Frames between keyframes |
| 0x16 | 4 | index_offset | Frame index offset (usually 48) |
| 0x1A | 4 | data_offset | Frame payload offset |
| 0x1E | 4 | total_size | Image size, excludes the trailer |
| 0x22 | 14 | reserved | Zero-filled |

### 6.4 NBA_INDEX_ENTRY (16 bytes each)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | offset | Payload offset (≥ data_offset) |
| 0x04 | 4 | size | Payload bytes (≥ 2) |
| 0x08 | 2 | frame_type | 0 = keyframe, 1 = delta |
| 0x0A | 2 | rect_count | ≤ 4096, must equal payload rect_count |
| 0x0C | 4 | flags | Reserved, zero-filled |

### 6.5 NBA_RECT_HEADER (12 bytes each)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 2 | x | Left edge |
| 0x02 | 2 | y | Top edge |
| 0x04 | 2 | width | Rect width |
| 0x06 | 2 | height | Rect height |
| 0x08 | 4 | data_size | Compressed pixel bytes (§6.7) |

### 6.6 Pixel Formats

| Value | Name | Description |
|-------|------|-------------|
| 0 | BGRA8888 | 32-bit BGRA, little-endian, 4 bytes/pixel |

### 6.7 Compression

| Value | Name | Description |
|-------|------|-------------|
| 0 | NONE | Raw BGRA8888, `data_size = w × h × 4` |
| 1 | RLE | Control-byte runs |
| 2 | DEFLATE | Raw zlib stream, `windowBits = -15` |

RLE control byte: `0x00..0x7F` is a literal run of `ctrl + 1` pixels
followed by `count × 4` BGRA bytes; `0x80..0xFF` is a repeat run of
`(ctrl - 0x80) + 1` pixels of the single BGRA value that follows.

### 6.8 Frame Rules

- Payloads are strictly `frame_count`, in index order, starting at `data_offset`.
- The payload's first `uint16` (`rect_count`) must equal the index entry's `rect_count`.
- Rectangles must lie inside `width × height`, and the rectangle walk must
  fully consume `entry.size`.
- A keyframe clears the target buffer before drawing; delta frames draw only
  their rectangles on top of the previous state.
- `nba_validate()` (`libnba.a`) checks every rule in a fixed order: magic →
  version → dimensions → `total_size == image length` → offsets → per-entry
  extent → rectangle walk. The loader re-checks bounds while decoding, and
  `mknba --verify` runs the same validator after encoding.

### 6.9 Constraints

| Property | Value |
|----------|-------|
| Header size | 48 B |
| Index entry size | 16 B |
| Rect header size | 12 B |
| Max width / height | 8192 px |
| Max rects per frame | 4096 |
| Signature trailer | 160 B (external, §2.1) |

---

## 7. NVTX — Nebulon Event Log

**Purpose:** Crash-safe, tamper-evident structured event log (EVTX-grade).  
**Versions:** v4.0  
**Magic:** File=`"NVTX"`, Chunk=`"NvCk"`, Footer=`"NvFt"`, Commit=`"NvDn"`

### 7.1 File Layout

```
Offset      Structure
──────────  ──────────────────────────────────
0x000000    File Header                   (4096 B)
0x001000    Chunk 0                       (65536 B)
0x011000    Chunk 1                       (65536 B)
            ...
            Chunk N-1                     (65536 B)
            File Footer                   (64 B)
```

**Chunk layout:**
```
+---------------------------+
| Chunk Header              |  512 bytes
+---------------------------+
| Record[0]                 |  variable (72..576 B)
+---------------------------+
| Record[1]                 |
+---------------------------+
| ...                       |
+---------------------------+
| Free Record / Free Space  |
+---------------------------+
```

### 7.2 NVTX_FILE_HEADER (4096 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x000 | 4 | magic | `"NVTX"` |
| 0x004 | 2 | format_version_major | `4` |
| 0x006 | 2 | format_version_minor | `0` |
| 0x008 | 2 | header_size | `4096` |
| 0x00A | 2 | flags | Bit 0: dirty |
| 0x00C | 1 | architecture | `0` = x86_64 |
| 0x00D | 1 | endianness | `0` = little-endian |
| 0x00E | 1 | record_version | `4` |
| 0x00F | 1 | reserved_h0 | Zero |
| 0x010 | 8 | creation_time_utc_us | Microsecond epoch |
| 0x018 | 8 | modification_time_utc_us | Microsecond epoch |
| 0x020 | 16 | log_uuid | Log session UUID |
| 0x030 | 16 | boot_uuid | Boot session UUID |
| 0x040 | 16 | machine_uuid | Machine UUID |
| 0x050 | 8 | global_sequence | Monotonic record ID |
| 0x058 | 4 | chunk_count | Number of chunks |
| 0x05C | 4 | total_record_count | Total records in file |
| 0x060 | 4 | first_chunk_offset | Usually `0x1000` |
| 0x064 | 4 | last_chunk_offset | Offset to last chunk |
| 0x068 | 4 | file_size | Total file size |
| 0x06C | 4 | registry_version | event-codes.csv version |
| 0x070 | 4 | header_checksum | CRC-32 over this header |
| 0x074 | 12 | reserved_before | Zero |
| 0x080 | 16 | os_code | `"NEBBOOT"`, `"NEB1PRO"`, etc. |
| 0x090 | 108 | reserved_after | Zero |
| 0x100 | 3840 | extended | String pool (§7.8) + future |

### 7.3 NVTX_CHUNK_HEADER (512 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x000 | 4 | magic | `"NvCk"` |
| 0x004 | 4 | chunk_size | `65536` |
| 0x008 | 2 | header_size | `512` |
| 0x00A | 2 | flags | Bit 0: dirty |
| 0x00C | 4 | reserved_h0 | Zero |
| 0x010 | 8 | first_record_id | First record sequence |
| 0x018 | 8 | last_record_id | Last record sequence |
| 0x020 | 4 | record_count | Records in this chunk |
| 0x024 | 4 | records_data_size | Bytes used by records |
| 0x028 | 4 | records_crc32 | CRC-32 over all record data |
| 0x02C | 4 | header_crc32 | CRC-32 over this header |
| 0x030 | 8 | chunk_creation_utc_us | Chunk creation time |
| 0x038 | 16 | chunk_uuid | Chunk UUID |
| 0x048 | 200 | reserved1 | Zero |
| 0x100 | 238 | reserved2 | Zero |

### 7.4 NVTX_RECORD (72..576 bytes, variable)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x000 | 4 | magic | `"NvRc"` |
| 0x004 | 1 | version | `4` |
| 0x005 | 1 | reserved0 | Zero |
| 0x006 | 2 | record_size | Total on-disk size (aligned to 8B) |
| 0x008 | 2 | message_length | Message length (0..500) |
| 0x00A | 8 | timestamp_utc_us | Microsecond epoch |
| 0x012 | 8 | event_code | Event code string (null-padded) |
| 0x01A | 1 | severity | 0=INFO 1=WARN 2=CRITICAL |
| 0x01B | 1 | failure | 0=ok 1=failure occurred |
| 0x01C | 4 | error_code | Numeric error code |
| 0x020 | 1 | component_idx | Index into string pool |
| 0x021 | 1 | source_idx | Index into string pool |
| 0x022 | 1 | task_idx | Index into string pool |
| 0x023 | 1 | reserved1 | Zero |
| 0x024 | 4 | pid | Process ID |
| 0x028 | 2 | cpu_id | CPU core ID |
| 0x02A | 16 | boot_session_id | Boot session UUID |
| 0x03A | 4 | sequence | Per-record sequence number |
| 0x03E | 2 | flags | Record flags |
| 0x040 | 500 | message | Variable-length message (UTF-8) |
| 0x234 | 4 | record_checksum | CRC-32 over header+message |
| 0x238 | 4 | commit_marker | `"NvDn"` |

**On-disk sizes:**
- Empty message: 72 B (header 63 + CRC32 4 + commit 4, aligned to 8)
- Full message: 576 B (header 63 + message 500 + CRC32 4 + commit 4, aligned to 8)

### 7.5 NVTX_FREE_RECORD (196 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x000 | 4 | magic | `\xDE\xAD\xDE\xAD` |
| 0x004 | 4 | free_size | Total free block size |
| 0x008 | 188 | padding | Zero-filled |

### 7.6 NVTX_FILE_FOOTER (64 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `"NvFt"` |
| 0x04 | 4 | footer_size | `64` |
| 0x08 | 8 | last_valid_record_id | Highest valid record ID |
| 0x10 | 4 | valid_record_count | Total valid records |
| 0x14 | 4 | highest_sequence | Highest sequence number |
| 0x18 | 16 | file_uuid | Same as header log_uuid |
| 0x028 | 8 | last_event_time_utc_us | Last event timestamp |
| 0x030 | 4 | footer_checksum | CRC-32 over this footer |
| 0x034 | 4 | commit_marker | `"NvFt"` |
| 0x038 | 8 | reserved | Zero |

### 7.7 Severity Levels

| Value | Name | Description |
|-------|------|-------------|
| 0 | INFO | Informational event |
| 1 | WARN | Warning event |
| 2 | CRITICAL | Critical failure |

### 7.8 String Pool (v4)

The file header's `extended` region (offset `0x100`, 3840 bytes max)
contains a string pool that maps 1-byte indices to strings.

```
+---------------------------+
| uint16_t count            |  2 bytes
| uint16_t reserved         |  2 bytes
+---------------------------+
| Entry[0]                  |  [uint8_t len][char data[len]]
| Entry[1]                  |
| ...                       |
+---------------------------+
```

- **Max entries:** 255 (1-byte index)
- **Max string length:** 255 B
- **Max pool size:** 3836 B

Used for `component`, `source`, and `task` fields in records,
replacing v3's inline fixed-size strings.

### 7.9 Integrity Guarantees

| Level | Checksum | Scope |
|-------|----------|-------|
| Record | CRC-32 | record header + message |
| Chunk | CRC-32 | all record data in chunk |
| Chunk header | CRC-32 | chunk header only |
| File header | CRC-32 | file header only |
| File footer | CRC-32 | file footer only |

### 7.10 Crash Recovery

1. On mount, check file header `dirty` flag
2. If dirty, scan chunks for dirty flags
3. Truncate to last chunk with valid `header_crc32`
4. Within each chunk, scan for `commit_marker == "NvDn"`
5. Records without valid commit marker are discarded
6. Free records (`0xDEADDEAD`) allow space reclamation

### 7.11 Constraints

| Parameter | Limit |
|-----------|-------|
| File header size | 4096 B |
| Chunk size | 65,536 B |
| Chunk header size | 512 B |
| Max message length | 500 B |
| Record alignment | 8 B |
| Min record size | 72 B |
| Max record size | 576 B |
| Footer size | 64 B |
| Max file size | 100 MB |
| String pool max | 3836 B |

---

## 8. Encryption Layer

### 8.1 Overview

NBM and nebuloader.efi files can be encrypted with AES-256-GCM
authenticated encryption. Encryption is applied to the entire file
content (including any internal signatures).

### 8.2 Encrypted File Layout

```
+---------------------------+
| NEB_ENC_HEADER            |  64 bytes
+---------------------------+
| Ciphertext                |  Same size as plaintext
+---------------------------+
| GCM Tag                   |  16 bytes
+---------------------------+
```

### 8.3 NEB_ENC_HEADER (64 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `"NBEN"` |
| 0x04 | 2 | version | `1` |
| 0x06 | 2 | algorithm | `1` = AES-256-GCM |
| 0x08 | 8 | key_id | `SHA-256(master_key)[0..7]` |
| 0x10 | 12 | nonce | Random GCM nonce |
| 0x1C | 4 | plaintext_size | Original file size |
| 0x20 | 4 | ciphertext_size | Encrypted data size |
| 0x24 | 2 | tag_size | `16` |
| 0x26 | 2 | file_type | 1=NBM 2=EFI 3=KERNEL |
| 0x28 | 2 | flags | Signed, compressed flags |
| 0x2A | 2 | reserved | Zero |
| 0x2C | 16 | reserved2 | Zero |

### 8.4 Key Hierarchy

```
Master Key (32 bytes, stored in keyfile)
  │
  ├─ HKDF-SHA256(salt, key_id ‖ file_type ‖ flags)
  │   = File Key (32 bytes)
  │
  └─ AES-256-GCM(nonce, File Key, plaintext)
      = Ciphertext + 16-byte Tag
```

### 8.5 Key File Layout

```
+---------------------------+
| NEB_ENC_KEYFILE           |  112 bytes
+---------------------------+
```

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `"NBKM"` |
| 0x04 | 2 | version | `1` |
| 0x06 | 2 | algorithm | Key derivation algorithm |
| 0x08 | 2 | key_size | `32` |
| 0x0A | 8 | key_id | Key identifier |
| 0x12 | 32 | salt | HKDF salt |
| 0x32 | 32 | master_key | Encrypted master key |
| 0x52 | 16 | tag | GCM tag |
| 0x62 | 16 | reserved | Zero |

### 8.6 File Type Filtering

| Extension | Encrypted | Notes |
|-----------|-----------|-------|
| `.nbm` | Yes | All NBM modules |
| `nebuloader.efi` | Yes | UEFI boot manager only |
| `BOOTX64.EFI` | No | Root of trust — never encrypted |
| `.nbt` | No | Configuration — signed only |
| `.ncfg` | No | Configuration — signed only |
| `.nba` | No | Boot animation — signed only |
| `.nvtx` | No | Log — no encryption |

---

## 9. Boot Chain Integration

### 9.1 Boot Sequence

```
POWER ON
  │
  ├─ UEFI Firmware
  │   └─ BOOTX64.EFI (root of trust, never signed/encrypted)
  │       └─ nebuloader.efi (Ed25519 verified, AES-256-GCM encrypted)
  │           ├─ Load nebulon.nbt (Ed25519 verified)
  │           ├─ Read {GUID}.ncfg (Ed25519 verified, anti-rollback)
  │           ├─ Show splash: EFI/NEBULON/display (.nba, Ed25519 verified, fail closed)
  │           ├─ Load {GUID}.nbm (Ed25519 verified, AES-256-GCM encrypted)
  │           │   ├─ nbm_open → validate → parse → checksum → relocate
  │           │   └─ nbm_execute → nbm_main(NBM_CONTEXT)
  │           │       ├─ Load kernel (ELF64)
  │           │       ├─ Load 10 drivers
  │           │       └─ ExitBootServices → jump to kernel
  │           └─ On failure: increment fail_counter in NCFG
  │               └─ After 3 failures: boot Recovery.nbm
  │
  └─ KERNEL
```

### 9.2 Verification Order

For each file loaded during boot:

1. **Read file** from ESP
2. **Decrypt** (if encrypted) — AES-256-GCM with master key
3. **Validate format** — magic, version, header bounds
4. **Verify checksum** — CRC-32/CRC-64
5. **Verify signature** — Ed25519 via `neb_verify_*()`
6. **Check anti-rollback** — `security_version >= min_security_version`
7. **Check expiration** — `current_time <= expiration` (if set)
8. **Load/execute** — format-specific operations

### 9.3 File System Layout

```
\EFI\
  \BOOT\
    BOOTX64.EFI              ← Transferer (root of trust)
  \NEBULON\
    nebuloader.efi            ← Boot manager (signed + encrypted)
    nebulon.nbt               ← Boot table (signed)
    log\
      Boot.nvtx               ← Event log
    manifest\
      {GUID}.nbm              ← Boot module (signed + encrypted)
      Recovery.nbm            ← Recovery module (signed + encrypted)
    Configuration\
      {GUID}.ncfg             ← Configuration (signed, mutable region)
    display                   ← Boot animation (.nba, signed)
```

---

## 10. Error Codes

### 10.1 NBM Errors

| Code | Name | Description |
|------|------|-------------|
| 0 | NBM_SUCCESS | Success |
| 1 | NBM_ERROR_INVALID_PARAMETER | Invalid parameter |
| 2 | NBM_ERROR_INVALID_MAGIC | Invalid NBM magic |
| 3 | NBM_ERROR_UNSUPPORTED_VERSION | Unsupported version |
| 4 | NBM_ERROR_CORRUPTED | Corrupted file |
| 5 | NBM_ERROR_INVALID_HEADER | Invalid header |
| 6 | NBM_ERROR_INVALID_SECTION | Invalid section |
| 7 | NBM_ERROR_INVALID_RELOCATION | Invalid relocation |
| 8 | NBM_ERROR_RELOCATION_FAILED | Relocation failed |
| 9 | NBM_ERROR_INVALID_ENTRY | Invalid entry point |
| 10 | NBM_ERROR_INVALID_ENTRY_POINT | Entry point not found |
| 11 | NBM_ERROR_OUT_OF_MEMORY | Memory allocation failed |
| 12 | NBM_ERROR_BUFFER_TOO_SMALL | Buffer too small |
| 13 | NBM_ERROR_UNSUPPORTED_FORMAT | Format not supported |
| 14 | NBM_ERROR_LOAD_FAILED | Loader failed |
| 15 | NBM_ERROR_CHECKSUM | Checksum mismatch |
| 16 | NBM_ERROR_SIGNATURE | Signature verification failed |
| 17 | NBM_ERROR_BUILD | Builder failed |
| 18 | NBM_ERROR_COMPILER | Compiler failed |
| 19 | NBM_ERROR_LINKER | Linker failed |
| 20 | NBM_ERROR_INTERNAL | Internal error |
| 21 | NBM_ERROR_IMPORT_NOT_FOUND | Import not resolved |

### 10.2 NBT Errors

| Code | Name | Description |
|------|------|-------------|
| 0 | NBT_SUCCESS | Success |
| 1 | NBT_ERROR_INVALID_PARAMETER | Invalid parameter |
| 2 | NBT_ERROR_MEMORY_FAILURE | Memory allocation failed |
| 3 | NBT_ERROR_INVALID_MAGIC | Invalid NBT magic |
| 4 | NBT_ERROR_UNSUPPORTED_VERSION | Unsupported version |
| 5 | NBT_ERROR_INVALID_HEADER | Invalid header |
| 6 | NBT_ERROR_INVALID_ENTRY_TABLE | Entry table invalid |
| 7 | NBT_ERROR_ENTRY_NOT_FOUND | Entry not found |
| 8 | NBT_ERROR_INVALID_ENTRY | Invalid entry |
| 9 | NBT_ERROR_INVALID_PATH | Invalid path |
| 10 | NBT_ERROR_SIGNATURE_FAILURE | Signature failed |
| 11 | NBT_ERROR_SECURITY_POLICY | Security policy rejected |
| 12 | NBT_ERROR_BUFFER_TOO_SMALL | Buffer too small |
| 13 | NBT_ERROR_UNSUPPORTED | Feature not implemented |
| 14 | NBT_ERROR_CORRUPTED | Data corruption detected |
| 15 | NBT_ERROR_INTERNAL | Internal error |
| 16 | NBT_ERROR_INDEX_OUT_OF_RANGE | Index out of range |
| 17 | NBT_ERROR_READ_ONLY | Table is read-only |
| 18 | NBT_ERROR_ALREADY_EXISTS | Entry already exists |
| 19 | NBT_ERROR_INVALID_PRIORITY | Invalid priority value |

### 10.3 NCFG Errors

| Code | Name | Description |
|------|------|-------------|
| 0 | NCFG_SUCCESS | Success |
| 1 | NCFG_ERROR_INVALID_PARAMETER | Invalid parameter |
| 2 | NCFG_ERROR_INVALID_MAGIC | Invalid NCFG magic |
| 3 | NCFG_ERROR_UNSUPPORTED_VERSION | Unsupported version |
| 4 | NCFG_ERROR_CORRUPTED | Data corruption |
| 5 | NCFG_ERROR_INVALID_HEADER | Invalid header |
| 6 | NCFG_ERROR_SECTION_NOT_FOUND | Section not found |
| 7 | NCFG_ERROR_KEY_NOT_FOUND | Key not found |
| 8 | NCFG_ERROR_INVALID_KEY | Invalid key |
| 9 | NCFG_ERROR_INVALID_VALUE | Invalid value |
| 10 | NCFG_ERROR_BUFFER_TOO_SMALL | Buffer too small |
| 11 | NCFG_ERROR_SIGNATURE | Signature verification failed |
| 12 | NCFG_ERROR_ROLLBACK | Security version rollback |
| 13 | NCFG_ERROR_EXPIRED | Signature expired |
| 14 | NCFG_ERROR_READ_ONLY | Configuration is read-only |
| 15 | NCFG_ERROR_MAX_SECTIONS | Maximum sections reached |
| 16 | NCFG_ERROR_MAX_KEYS | Maximum keys reached |
| 17 | NCFG_ERROR_INTERNAL | Internal error |

### 10.4 NBA Errors

| Code | Name | Description |
|------|------|-------------|
| 0 | NBA_SUCCESS | Success |
| 1 | NBA_ERROR_INVALID_PARAMETER | Invalid parameter |
| 2 | NBA_ERROR_OUT_OF_MEMORY | Out of memory |
| 3 | NBA_ERROR_FILE_NOT_FOUND | File not found |
| 4 | NBA_ERROR_FILE_READ_FAILED | File read failed |
| 5 | NBA_ERROR_FILE_WRITE_FAILED | File write failed |
| 6 | NBA_ERROR_INVALID_MAGIC | Invalid NBA magic |
| 7 | NBA_ERROR_INVALID_VERSION | Unsupported version |
| 8 | NBA_ERROR_INVALID_DIMENSIONS | Invalid width/height |
| 9 | NBA_ERROR_INVALID_OFFSET | Invalid file offset |
| 10 | NBA_ERROR_INVALID_RECT | Invalid rectangle |
| 11 | NBA_ERROR_INTEGER_OVERFLOW | Integer overflow |
| 12 | NBA_ERROR_DATA_TRUNCATED | Data truncated |
| 13 | NBA_ERROR_BUFFER_TOO_SMALL | Buffer too small |
| 14 | NBA_ERROR_COMPRESSION_FAILED | Compression failed |
| 15 | NBA_ERROR_DECOMPRESSION_FAILED | Decompression failed |
| 16 | NBA_ERROR_INVALID_FRAME_TYPE | Invalid frame type |
| 17 | NBA_ERROR_TOO_MANY_RECTS | Too many rectangles |
| 18 | NBA_ERROR_SIZE_MISMATCH | Header total_size does not match image length |

### 10.5 NVTX Errors

| Code | Name | Description |
|------|------|-------------|
| 0 | NVTX_SUCCESS | Success |
| 1 | NVTX_ERROR_INVALID_PARAMETER | Invalid parameter |
| 2 | NVTX_ERROR_INVALID_MAGIC | Invalid NVTX magic |
| 3 | NVTX_ERROR_UNSUPPORTED_VERSION | Unsupported version |
| 4 | NVTX_ERROR_CORRUPTED | Data corruption |
| 5 | NVTX_ERROR_INVALID_HEADER | Invalid header |
| 6 | NVTX_ERROR_INVALID_CHUNK | Invalid chunk |
| 7 | NVTX_ERROR_INVALID_RECORD | Invalid record |
| 8 | NVTX_ERROR_CHUNK_FULL | Chunk is full |
| 9 | NVTX_ERROR_FILE_FULL | File is full |
| 10 | NVTX_ERROR_WRITE_FAILED | Write failed |
| 11 | NVTX_ERROR_SYNC_FAILED | fsync failed |
| 12 | NVTX_ERROR_BUFFER_TOO_SMALL | Buffer too small |
| 13 | NVTX_ERROR_NOT_INITIALIZED | Log not initialized |
| 14 | NVTX_ERROR_INTERNAL | Internal error |

### 10.6 Encryption Errors

| Code | Name | Description |
|------|------|-------------|
| 0 | NEB_ENC_OK | Success |
| -1 | NEB_ENC_ERROR | Generic error |
| -2 | NEB_ENC_BAD_HEADER | Invalid encrypted header |
| -3 | NEB_ENC_BAD_KEY | Wrong key or corrupted keyfile |
| -4 | NEB_ENC_AUTH_FAILED | GCM tag mismatch (tampered) |
| -5 | NEB_ENC_ALLOC_FAILED | Memory allocation failed |

### 10.7 Verification Errors (neb_verify)

| Code | Name | Description |
|------|------|-------------|
| 0 | NEB_VERIFY_OK | Verification passed |
| -1 | NEB_VERIFY_ERROR | Internal error |
| -2 | NEB_VERIFY_BAD_COMMIT | Commit marker missing |
| -3 | NEB_VERIFY_BAD_ALGORITHM | Unsupported algorithm |
| -4 | NEB_VERIFY_BAD_CHECKSUM | Checksum mismatch |
| -6 | NEB_VERIFY_KEY_UNTRUSTED | Key not in trust table |
| -7 | NEB_VERIFY_SIG_EXPIRED | Signature has expired |
| -8 | NEB_VERIFY_ROLLBACK | Security version downgrade |
| -10 | NEB_VERIFY_BAD_SIGNATURE | Signature verification failed |
| -11 | NEB_VERIFY_NOT_SIGNED | File has no signature block |
| -12 | NEB_VERIFY_TAMPERED | Data hash mismatch |

---

## 11. Tools

| Tool | Location | Description |
|------|----------|-------------|
| `mknbm` | `boot/nbm/tools/mknbm/` | ELF → NBM converter |
| `mknbt` | `boot/nbt/tools/mknbt/` | NBT creation/management |
| `mkncfg` | `boot/ncfg/tools/mkncfg/` | INI → NCFG converter (`--mutable` marks runtime-writable keys) |
| `ncfg-edit` | `boot/ncfg/tools/ncfg-edit/` | NCFG key-value editor (save drops the trailer → re-sign) |
| `ncfg-view` | `boot/ncfg/tools/ncfg-view/` | NCFG inspector (default view shows signature status) |
| `ncfg-sign` | `boot/ncfg/tools/ncfg-sign/` | Ed25519 signing of `.ncfg` (`-keygen` for the format's pair) |
| `ncfg-verify` | `boot/ncfg/tools/ncfg-verify/` | `NEB_SIG_BLOCK` verification of `.ncfg` |
| `nbm-sign` | `boot/nbm/tools/nbm-sign/` | Ed25519 signing of `.nbm` |
| `nbm-verify` | `boot/nbm/tools/nbm-verify/` | `NEB_SIG_BLOCK` / internal-seal verification |
| `nbm-encrypt` | `boot/nbm/tools/nbm-encrypt/` | AES-256-GCM encryption of `.nbm` |
| `nbm-decrypt` | `boot/nbm/tools/nbm-decrypt/` | AES-256-GCM decryption of `.nbm.enc` |
| `nbt-sign` | `boot/nbt/tools/nbt-sign/` | Ed25519 signing of `.nbt` |
| `nbt-verify` | `boot/nbt/tools/nbt-verify/` | `NEB_SIG_BLOCK` verification of `.nbt` |
| `mknba` | `boot/nba/tools/mknba/` | PNG frames → NBA2 converter (`--verify` structural self-check) |
| `nba-gen` | `boot/nba/tools/nba-gen/` | Synthetic NBA2 fixture generator (no libpng) |
| `nba-view` | `boot/nba/tools/nba-view/` | NBA inspector (default / `--raw` / `--json`, shows trailer status) |
| `nba-sign` | `boot/nba/tools/nba-sign/` | Ed25519 whole-image signing of `.nba` (`-keygen` for the format's pair) |
| `nba-verify` | `boot/nba/tools/nba-verify/` | `NEB_SIG_BLOCK` verification of `.nba` |

> Every NBM tool is built by `make -C boot/nbm` into
> `boot/nbm/build/bin/`; the NBT tools by `make -C boot/nbt` into
> `boot/nbt/build/bin/`; the NCFG tools by `make -C boot/ncfg` into
> `boot/ncfg/build/bin/` (host-only — nebuloader compiles
> `ncfg_loader.c` itself); the NBA tools by `make -C boot/nba` into
> `boot/nba/build/bin/` (host-only — nebuloader links the verify
> path, not the encoder). Shared NBM host code lives in
> `boot/nbm/tools/common/` (compiled into the NBT, NCFG and NBA tools
> too — one signing implementation); keys and their generation live
> under `security/key-management/` (per file format — `security/nbm/`,
> `security/nbt/`, `security/ncfg/` and `security/nba/` for the
> signing pairs, `encryption/nbm/` for the master key).
> `nbm-verify`, `nbt-verify`, `ncfg-verify` and `nba-verify` are the
> standalone verify CLIs (by default each runs the bootloader's own
> verifier against the embedded `TRUSTED_PUBKEY` /
> `NBT_TRUSTED_PUBKEY` / `NCFG_TRUSTED_PUBKEY` /
> `NBA_TRUSTED_PUBKEY`);
> key generation is built in (`nbm-sign -keygen`,
> `nbt-sign -keygen`, `ncfg-sign -keygen`, `nba-sign -keygen`,
> `nbm-encrypt -keygen`). Signing and encryption are host-only —
> `nebuloader.efi` can neither sign nor encrypt; `.ncfg` and `.nba`
> are signed only (no encryption). The complete NBM
> specification is `boot/nbm/spec.md`, the NBT one `boot/nbt/spec.md`,
> the NCFG one `boot/ncfg/spec.md`, the NBA one `boot/nba/spec.md`.

### Build Commands

```bash
# NBM library + mknbm + all NBM host tools
make -C boot/nbm clean && make -C boot/nbm

# NBT library + mknbt
make -C boot/nbt clean && make -C boot/nbt

# NCFG library + all host tools
make -C boot/ncfg clean && make -C boot/ncfg

# NBA library + all host tools
make -C boot/nba clean && make -C boot/nba

# Run the NBM master test suite (library checks + every tool binary)
make -C boot/nbm test

# Run the NBT / NCFG / NBA master test suites the same way
make -C boot/nbt test
make -C boot/ncfg test
make -C boot/nba test
```

---

*End of specification.*
