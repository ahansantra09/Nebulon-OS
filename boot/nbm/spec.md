# Nebulon Boot Module (NBM) Master Specification

**Version:** 2.3.1.4
**Date:** 2026-12-05
**Classification:** INTERNAL

---



> **Implementation alignment note (2026-12-06):** This file is the binary-format reference. Its older build/deploy examples and legacy path references are superseded by `boot/README.md`, `boot/Boot-flow.md`, `boot/guidelines.md` and `boot/SECURITY-HARDENING-PLAN.md`. Current key-management source is under `crypto/key-management/`; shared cryptographic source is under `crypto/`. NBM and Stage-2 boot artifacts are packaged as NBDE v1 envelopes containing NBEN v2 encrypted payloads. The TPM device identity and PCR 7 policy are required; NBEN-only and plaintext fallback paths are rejected. The local deploy target is not a valid secure deployment path; use the CI secure staging process.

## Preface

This file is the **single authoritative specification** for everything under
`boot/nbm/`. It supersedes and replaces the following, which no longer exist:

| Superseded file | Absorbed into |
|-----------------|---------------|
| `security/crypto/verification/host/spec.md` | Part 2 |
| `security/crypto/verification/host/spec/SECURITY-SPEC.md` | Part 2 |
| `security/crypto/encryption/host/spec.md` | Part 3 |
| `security/crypto/encryption/guidelines.md` | Part 4 |

### What NBM is — and is not

> **NBM is the Nebulon _Boot_ Module format. Every `.nbm` is an image the
> bootloader (`nebuloader.efi`) loads and runs before any kernel exists.**

* **NBM is never a kernel image.** The kernel is `nbkrnl.nkrn`, a separate
  format produced by `kernel/nkrn/tools/mknkrn`. It is never built by
  `mknbm`, never carries an NBM header, and is never loaded by `libnbm`.
* **NBM is never a driver package.** Drivers are `.nbdrv`, produced by
  `mknbdrv`.
* `module_type` therefore has **no `kernel` value**, and `mknbm
  --module-type kernel` is rejected with an explanatory error.
* The `NEB_ENC_FILE_KERNEL` constant in Part 3 is a *file-type selector* for
  the encryption layer ("which file do I encrypt"), not an NBM module class.

### Document map

| Part | Subject | Lives in |
|------|---------|----------|
| **1** | Container format, loader API, `mknbm` | `boot/nbm/` |
| **2** | Signing, verification, keys, anti-rollback | `security/crypto/verification/` |
| **3** | Encryption, key derivation, keyfiles | `security/crypto/encryption/` |
| **4** | Build → deploy → sign → test workflow | `boot/nbm/Makefile`, `boot/nbm/tools/` |

### Revision history

| Version | Date | Change |
|---------|------|--------|
| 1.1 | 2026-09 | Original `boot/nbm/spec.md` |
| 1.0 / 7.0 / 1.0.0.0 | 2026-09 | Standalone security and encryption specs |
| **2.3.1.4** | **2026-12-06** | Added TPM monotonic boot-attempt/success callbacks to the NBM runtime ABI; NCFG Boot.fail is now a non-authoritative mirror. NBDE v1 is required for Stage-2 and NBM artifacts. |
| **2.3.1.2** | **2026-10-13** | Consolidated into this master spec. Format major bumped to **2**, minor to **3** (breaking on-disk change). `module_type` renumbered and stripped of `kernel`. Host tooling consolidated into five NBM-only tools under `boot/nbm/tools/` (`mknbm`, `nbm-sign`, `nbm-verify`, `nbm-encrypt`, `nbm-decrypt`); sign/encrypt removed from the bootloader (verify-only / decrypt-only), `libnbmsign.a` and the `security-host/` + `encryption/host/` trees eliminated. Key material and keygen code live under `security/key-management/` (per file format), not under `boot/nbm/tools/`. |

---

# Part 1 — NBM Container Format

## 1.1 Overview

The Nebulon Boot Module (NBM) defines the binary format for loadable boot
modules in Nebulon-OS. Each `.nbm` file is a self-contained executable image
with sections, relocations, imports, and exports, sealed by a CRC-64 over a
canonical region and one final external Ed25519 signature trailer.

## 1.2 File Layout

```
+---------------------------+
| NBM_HEADER (256 B)        |
+---------------------------+
| Section Table             |
+---------------------------+
| Relocation Table          |
+---------------------------+
| Import Table (optional)   |
+---------------------------+
| Export Table (optional)   |
+---------------------------+
| Metadata (optional)       |
+---------------------------+
| Signature (520 B, optional)|
+---------------------------+
| Section Data              |
+---------------------------+
+---------------------------+
| NEB_SIG_BLOCK (160 B)     |  <- external trailer, appended last
+---------------------------+
```

The `NEB_SIG_BLOCK` is the single signature used for new NBM images. The
legacy internal signature descriptor is reserved and emitted as NONE.

## 1.3 Header (256 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `0x304D424E` ("NBM0") |
| 0x04 | 2 | version_major | Format version major = **2** |
| 0x06 | 2 | version_minor | Format version minor = **3** |
| 0x08 | 2 | architecture | CPU architecture (`1` = x86_64) |
| 0x0A | 2 | module_type | See §1.13 |
| 0x0C | 4 | flags | See §1.12 |
| 0x10 | 8 | image_size | Total image size in bytes |
| 0x18 | 8 | entry_point | Offset to entry point |
| 0x20 | 8 | preferred_base | Preferred load address |
| 0x28 | 4 | section_count | Number of sections |
| 0x2C | 4 | relocation_count | Number of relocations |
| 0x30 | 8 | section_table_offset | Offset to section table |
| 0x38 | 8 | relocation_table_offset | Offset to relocation table |
| 0x40 | 8 | import_table_offset | Offset to import table |
| 0x48 | 8 | export_table_offset | Offset to export table |
| 0x50 | 4 | import_count | Number of imports |
| 0x54 | 4 | export_count | Number of exports |
| 0x58 | 8 | checksum | CRC-64 over the canonical region (§1.11) |
| 0x60 | 16 | module_id | UUID |
| 0x70 | 64 | reserved | Zero |
| 0xB0 | 64 | reserved2 | Zero |
| 0xF0 | 16 | reserved3 | Zero |

**Total header size: 256 bytes (0x100)**, enforced at compile time by
`NBM_STATIC_ASSERT(sizeof(NBM_HEADER) == 256, header_size)`.

`version_major`/`version_minor` are stamped from `NBM_VERSION_MAJOR` /
`NBM_VERSION_MINOR` in `include/nbm_types.h`. The loader rejects any image
whose `version_major` differs (`NBM_ERROR_UNSUPPORTED_VERSION`).

### Host ELF input and load model

Boot-executable NBM modules are built from **ELF64 x86-64 ET_DYN**
position-independent images using `-fPIC -shared -Bsymbolic`. A fixed-address
`ET_EXEC` image is not a valid load-anywhere NBM module. The CI build checks
that the boot NBM is `ET_DYN` and has no dynamic relocation records.

`entry_point` is an offset within the NBM image. `preferred_base` is a
64-bit load-bias value, not a firmware allocation address; it is interpreted
with modulo-(2^{64}) arithmetic and may encode a negative two's-complement
bias when the ELF's lowest virtual address is below the NBM image's first
section-data offset. The loader computes the slide using the same unsigned
64-bit arithmetic.

PC-relative references within one image are invariant under a uniform load
slide and must not be adjusted as absolute pointers. Supported absolute and
relative relocation types are recorded in the NBM relocation table. An input
relocation type that the builder cannot represent must fail the build; it
must never be silently discarded.

## 1.4 Section Descriptor (112 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 64 | name | Section name (null-terminated) |
| 0x40 | 4 | type | Section type |
| 0x44 | 4 | flags | Section flags |
| 0x48 | 8 | file_offset | Offset to section data in file |
| 0x50 | 8 | virtual_address | Virtual address at load |
| 0x58 | 8 | file_size | Size of section data in file |
| 0x60 | 8 | memory_size | Size in memory (`>= file_size`) |
| 0x68 | 8 | alignment | Section alignment |

### Section types

| Value | Name | Description |
|-------|------|-------------|
| 0 | NULL | Unused section |
| 1 | TEXT | Executable code |
| 2 | RODATA | Read-only data |
| 3 | DATA | Initialized data |
| 4 | BSS | Uninitialized data |
| 5 | RELOCATION | Relocation table |
| 6 | IMPORT | Import table |
| 7 | EXPORT | Export table |
| 8 | METADATA | Module metadata |
| 9 | SIGNATURE | Digital signature (internal, §1.10) |

### Section flags

| Bit | Name | Description |
|-----|------|-------------|
| 0 | READ | Section is readable |
| 1 | WRITE | Section is writable |
| 2 | EXECUTE | Section is executable |
| 3 | ALLOCATE | Allocate in memory |
| 4 | DISCARD | Discard after loading |

## 1.5 Relocation Entry (24 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 8 | offset | Offset within section to patch |
| 0x08 | 8 | addend | Addend value |
| 0x10 | 4 | type | Relocation type |
| 0x14 | 4 | section | Target section index |

### Relocation types

| Value | Name | Description |
|-------|------|-------------|
| 0 | NONE | No relocation |
| 1 | ABSOLUTE64 | 64-bit absolute address |
| 2 | RELATIVE64 | 64-bit relative offset |
| 3 | RELATIVE32 | 32-bit relative offset |
| 4 | POINTER | Pointer-sized relocation |

## 1.6 Import Entry (144 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 64 | library | Library name (null-terminated) |
| 0x40 | 64 | symbol | Symbol name (null-terminated) |
| 0x80 | 8 | patch_offset | Offset to patch in image |
| 0x88 | 8 | address | Resolved address |

A `patch_offset` of `0` means "no in-image patch site": the loader resolves
the address but never writes through it, because image offset 0 is the
header.

## 1.7 Export Entry (72 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 64 | symbol | Symbol name (null-terminated) |
| 0x40 | 8 | address | Address of exported symbol |

## 1.8 Metadata (512 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 64 | module_name | Module name |
| 0x40 | 32 | module_version | Module version string |
| 0x60 | 64 | compiler | Compiler used |
| 0xA0 | 32 | build_date | Build date |
| 0xC0 | 32 | build_time | Build time |
| 0xE0 | 32 | target_os | Target OS |
| 0x100 | 256 | reserved | Zero |

## 1.9 Constraints

| Parameter | Limit |
|-----------|-------|
| Maximum sections | 64 |
| Maximum relocations | 65535 |
| File alignment | 4096 bytes |
| Section alignment | 4096 bytes |

## 1.10 Legacy Internal Signature Descriptor (`NBM_SIGNATURE`, 520 bytes)

This descriptor is retained for on-disk compatibility only. New NBM images
write `algorithm = NONE` and `signature_size = 0`. New images are authenticated
only by the final `NEB_SIG_BLOCK`; the signer refuses images with the legacy
`NBM_FLAG_SIGNED` bit set, preventing stacked signatures.

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | algorithm | Signature algorithm ID |
| 0x04 | 4 | signature_size | Size of signature data in use |
| 0x08 | 512 | signature | Signature data |

### Internal algorithm IDs

| Value | Name | Accepted by the loader? |
|-------|------|-------------------------|
| 0 | NONE | no |
| 1 | SHA256 | no (hash only, not a signature) |
| 2 | SHA512 | no (hash only, not a signature) |
| 3 | ED25519 | **yes — the only accepted value** |
| 4 | RSA4096 | no |

For `algorithm == 3`, `signature_size` must be `64` and
`signature[0..63]` holds `R ‖ S`; `signature[64..511]` must be zero.

> These IDs belong to `NBM_SIGNATURE_ALGORITHM` and are **unrelated** to the
> external block's IDs in §2.3. Both happen to use `3` for Ed25519, but they
> are separate enums in separate structures at separate offsets.

## 1.11 Checksum and the Canonical Region

The CRC-64 in `header.checksum` is computed over the **canonical region**:
the image `[0, image_size)` with two fields read as zero:

```
[0, 0x58) ‖ 8 zero bytes ‖ [0x60, SigOff+8)
          ‖ 512 zero bytes ‖ [SigOff+520, image_size)
```

* the 8-byte header checksum field at `0x58`, and
* `NBM_SIGNATURE.signature[]` at `SigOff+8`.

`algorithm` and `signature_size` **stay covered**, so the algorithm cannot be
swapped after signing. Because the signature bytes are excluded, writing them
cannot perturb the checksum and vice versa — this breaks the otherwise
circular dependency between the two values.

**CRC-64 parameters** (`src/nbm_checksum.c`):

| Parameter | Value |
|-----------|-------|
| Polynomial | `0x95AC3B5BC4724A02` (reflected) |
| Init / final XOR | `0xFFFFFFFFFFFFFFFF` |

The checksum is **always verified**. A zero checksum field is corruption,
never a bypass (`NBM_ERROR_CHECKSUM`).

The same canonical form feeds both `nbm_checksum()` and
`nbm_signature_digest()`, so the two can never disagree about what was signed.

## 1.12 Module Flags

| Bit | Name | Description |
|-----|------|-------------|
| 0 | RELOCATABLE | Module is position-independent |
| 1 | SIGNED | Internal signature present and valid |
| 2 | DEBUG | Module has debug info |
| 3 | COMPRESSED | Module is compressed |
| 4 | STRIPPED | Debug info stripped |

## 1.13 Module Types

Stamped by `mknbm --module-type`. These describe what a boot module **does
for the bootloader** — not what it runs on top of.

| Value | Name | Description |
|-------|------|-------------|
| 1 | BOOT | Generic boot module (**default**) |
| 2 | DRIVER | Boot-time helper/driver module |
| 3 | LIBRARY | Boot-time shared library |

**There is no `kernel` value.** `mknbm --module-type kernel` prints:

```
Error: 'kernel' is not a valid NBM module type.
       NBM is the bootloader module format; the kernel is
       nbkrnl.nkrn, produced by mknkrn, not by mknbm.
       Use: boot | driver | library
```

`module_type` is written into the header but is not read back as a
validation gate by the loader; it is descriptive metadata for tooling.

## 1.14 Sealing Order

New images are built unsigned by `mknbm`. After the image has been written and
its CRC-64 validated, the universal `nbm sign` command appends exactly one
Ed25519 `NEB_SIG_BLOCK`. The legacy internal `NBM_SIGNATURE` descriptor is
written with algorithm `NONE`; no second signature is generated. Legacy
internal-signature verification remains available only for compatibility.

**Fail-closed rule:** if `NBM_FLAG_SIGNED` is set and no trusted public key
has been installed via `nbm_set_trusted_key()`, the loader rejects the module
with `NBM_ERROR_SIGNATURE`.

## 1.15 Runtime Context

**Runtime ABI revision: 2.3.1.4.** Stage-2 Nebuloader and every NBM module
must be built against the same `nbm_context.h`; this runtime ABI revision is
independent of the on-disk NBM format version.

```c
typedef EFI_STATUS (*NBM_NCFG_SET_FAIL_COUNT_FN)(
    EFI_FILE_PROTOCOL *root,
    const uint8_t *entry_id,
    void *ncfg_buffer,
    uint32_t ncfg_size,
    uint32_t fail_count
);
typedef EFI_STATUS (*NBM_TPM_ENFORCE_VERSION_FN)(uint16_t security_version);
typedef EFI_STATUS (*NBM_TPM_MEASURE_IMAGE_FN)(
    const void *image, uint64_t image_size, const char *description
);
typedef EFI_STATUS (*NBM_TPM_BOOT_SUCCESS_FN)(void);

typedef struct {
    EFI_HANDLE       ImageHandle;
    EFI_SYSTEM_TABLE *SystemTable;
    uint8_t          entry_id[16];
    CHAR16           ncfg_path[128];

    EFI_FILE_PROTOCOL *NcfgRoot;
    void              *ncfg_buffer;
    uint32_t           ncfg_size;
    NBM_NCFG_SET_FAIL_COUNT_FN NcfgSetFailCount;

    NVTX_LOG_FN      NvtxLog;
    NVTX_LOGFAIL_FN  NvtxLogFail;
    NVTX_SHUTDOWN_FN NvtxShutdown;
    NBM_TPM_ENFORCE_VERSION_FN TpmEnforceSecurityVersion;
    NBM_TPM_MEASURE_IMAGE_FN TpmMeasureVerifiedImage;
    NBM_TPM_BOOT_SUCCESS_FN TpmRecordBootSuccess;
};

This is the only parameter passed to a module's entry point:

```c
typedef EFI_STATUS (*NBM_ENTRY_POINT)(NBM_CONTEXT *Context);
```

The NCFG root, buffer, size and callback are valid only while UEFI Boot
Services remain active. The callback updates the mutable failure counter,
recomputes the NCFG mutable-region checksum and durably writes the signed
configuration through the already-open boot-volume root. TpmRecordBootSuccess
commits the TPM monotonic success counter(s) after the verified kernel handoff
is ready. It is present even when NCFG is absent. Both are Stage-2 service
pointers using the module's normal C calling convention; neither is an EFIAPI
function pointer.

The normal boot NBM must verify NCFG and call `NcfgSetFailCount(..., 0)`
after all boot payloads have been verified and loaded, but **before** its
final `GetMemoryMap()` / `ExitBootServices()` sequence. This marks the boot
successful only when the kernel handoff is ready. The Recovery NBM must use
the same callback and persist the reset before requesting a cold reboot.
Failure to persist the NCFG mirror or the TPM success counter aborts the
handoff/recovery rather than silently clearing the counter. TPM NV counters
at 0x01800008 (attempts) and 0x01800009 (successes) are authoritative; the
mutable NCFG Boot.fail value is only a display/cache mirror. Recovery is
selected when attempts minus successes reaches three. The TPM counters are
monotonic and cannot be rolled back by replacing the NCFG file.

All `NVTX_*` pointers are `NULL` when NVTX is unavailable. Modules must
flush NVTX with `NvtxShutdown` before a recovery-triggered cold reset.

## 1.16 Loader API

### Lifecycle

```c
NBM_ERROR_CODE nbm_open(NBM_HANDLE *Handle, void *Image, size_t Size);
NBM_ERROR_CODE nbm_close(NBM_HANDLE *Handle);
```

### Parsing and validation

```c
NBM_ERROR_CODE nbm_parse(NBM_HANDLE *Handle);
NBM_ERROR_CODE nbm_validate(NBM_HANDLE *Handle);
```

### Loading and execution

```c
NBM_ERROR_CODE nbm_load(NBM_HANDLE *Handle);
NBM_ERROR_CODE nbm_execute(NBM_HANDLE *Handle, NBM_CONTEXT *Context);
```

### Relocations

```c
NBM_ERROR_CODE nbm_apply_relocations(NBM_HANDLE *Handle, uint64_t LoadAddress);
```

### Imports and exports

```c
NBM_ERROR_CODE nbm_resolve_imports(NBM_HANDLE *Handle,
                                   NBM_RESOLVE_FN resolver, void *Context);
NBM_ERROR_CODE nbm_find_export(NBM_HANDLE *Handle, const char *Symbol,
                               uint64_t *Address);
```

### Checksum and internal signature (loader side)

```c
NBM_ERROR_CODE nbm_checksum(NBM_HANDLE *Handle);        /* always strict   */
NBM_ERROR_CODE nbm_verify_signature(NBM_HANDLE *Handle); /* fail-closed    */
NBM_ERROR_CODE nbm_set_trusted_key(NBM_HANDLE *Handle, const uint8_t PublicKey[32]);
```

### Introspection (shared by loader and builder)

```c
uint64_t nbm_image_region_size(const void *Image, size_t Size);
uint64_t nbm_image_checksum(const void *Image, uint64_t Region);
uint64_t nbm_signature_offset(const void *Image, uint64_t Region);
NBM_ERROR_CODE nbm_signature_digest(const void *Image, uint64_t Region,
                                    uint64_t SigOffset, uint8_t Digest[32]);
```

### Sealing (host side, used by `mknbm`)

```c
NBM_ERROR_CODE nbm_update_checksum(void *Image, size_t Size);
```

The internal signing helper shown in older revisions is retained only in
compatibility tests. Production images use only the final `nbm sign` operation.

## 1.17 Error Codes

| Code | Name | Description |
|------|------|-------------|
| 0 | NBM_SUCCESS | Success |
| 1 | NBM_ERROR_INVALID_PARAMETER | Invalid parameter |
| 2 | NBM_ERROR_INVALID_MAGIC | Invalid magic |
| 3 | NBM_ERROR_UNSUPPORTED_VERSION | Unsupported version |
| 4 | NBM_ERROR_CORRUPTED | Corrupted file |
| 5 | NBM_ERROR_INVALID_HEADER | Invalid header |
| 6 | NBM_ERROR_INVALID_SECTION | Invalid section |
| 7 | NBM_ERROR_INVALID_RELOCATION | Invalid relocation |
| 8 | NBM_ERROR_RELOCATION_FAILED | Relocation failed |
| 9 | NBM_ERROR_INVALID_ENTRY | Invalid entry point |
| 10 | NBM_ERROR_INVALID_ENTRY_POINT | Invalid entry point |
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
| 21 | NBM_ERROR_IMPORT_NOT_FOUND | Import not found |

## 1.18 `mknbm`

Command-line utility that builds `.nbm` files from ELF objects.

```
mknbm <input.elf> <output.nbm> [options]

  --sign-key <file>     Ed25519 seed (raw 32 B or 64 hex chars)
  --module-type <type>  boot | driver | library   (default: boot)
  --name <s>            module name    (NBM_METADATA)
  --version <s>         module version
  --compiler <s>        compiler string
  --date <s>            build date
  --time <s>            build time
  --os <s>              target OS
  --library <s>         provider library for imports
  -h, --help            show this help
```

## 1.19 Build

```bash
make          # Build libnbm.a + libnbmcrypto.a + mknbm
make clean    # Clean build artifacts
make rebuild  # Full rebuild from scratch
make test     # Build and run the 36-check format/loader suite
```

---

# Part 2 — Security: Signing and Verification

## 2.1 Trust Chain

```
UEFI Firmware (ROM)
  └─ BOOTX64.EFI (Transferer) — root of trust, NOT signed
       └─ nebuloader.efi — Ed25519 signed
            ├─ nebulon.nbt       — Ed25519 signed
            ├─ {GUID}.ncfg       — Ed25519 signed (mutable region)
            └─ {GUID}.nbm        — Ed25519 signed, AES-256-GCM encrypted
                 └─ nbkrnl.nkrn  — separate format, built by mknkrn
```

## 2.2 External Signature Block (`NEB_SIG_BLOCK`, 160 bytes)

Every signed file ends with this packed block, appended by `nbm-sign`.

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | algorithm | `3` = Ed25519, `4` = ECDSA P-384 |
| 0x04 | 2 | key_version | Key rotation version |
| 0x06 | 2 | security_version | Anti-rollback counter |
| 0x08 | 8 | key_id | `SHA-256(pubkey)[0..7]` |
| 0x10 | 8 | timestamp | Signing time (unix epoch) |
| 0x18 | 8 | expiration | Expiry (0 = no expiry) |
| 0x20 | 32 | data_hash | `SHA-256(original data)` |
| 0x40 | 64 | signature | Ed25519 raw `R‖S`, or DER ECDSA P-384 (padded) |
| 0x80 | 2 | flags | See §2.4 |
| 0x82 | 2 | reserved | Must be zero |
| 0x84 | 24 | reserved2 | Must be zero |
| 0x9C | 4 | commit_marker | `0x4E454253` ("NEBS") |

**Total: 160 bytes** (`NEB_SIG_BLOCK_SIZE`).

Constants: `NEB_SIG_COMMIT_MARKER = 0x4E454253`, `NEB_KEY_ID_SIZE = 8`.

> **Correcting earlier revisions of these specs:** some drafts showed
> `algorithm = 1` for Ed25519, and one showed a completely different layout
> beginning with `magic = 0x5349474E "SIGN"`. Both were wrong. The layout
> above and the IDs below are what `include/neb_sign.h` defines and what the
> code implements.

## 2.3 Signature Algorithms

| ID | Name | Where supported |
|----|------|-----------------|
| 3 | `NEB_SIG_ALG_ED25519` | Host **and** freestanding boot code |
| 4 | `NEB_SIG_ALG_ECDSA_P384` | **Host only** (build/deploy time) |

Any other value yields `NEB_SIG_BAD_ALGORITHM`.

**Why ECDSA is host-only:** the 160-byte block cannot accommodate a 96-byte
ECDSA signature *plus* a 97-byte public key. Boot-time verification therefore
rejects ECDSA outright with `NEB_VERIFY_BAD_ALGORITHM` rather than attempting
a curve check the boot environment cannot support. ECDSA P-384 is available
on the host through `neb_verify_signature_ecdsa_p384()` /
`neb_sign_data_ecdsa_p384()` in `boot/nbm/tools/common/src/security/`
(linked into `nbm-sign` / `nbm-verify`, never into the bootloader).

## 2.4 Signature Flags

| Bit | Name | Meaning |
|-----|------|---------|
| 1 | `NEB_SIG_FLAG_REVOKED` | Signature has been revoked |

All other flag bits are reserved and must be zero.

## 2.5 Signed Message

The signature does **not** cover the raw file. It covers
`SHA-256(metadata_hash)` where the metadata hash binds every
policy-bearing field:

```
metadata = SHA-256( algorithm ‖ key_version ‖ security_version ‖
                    key_id ‖ timestamp ‖ expiration ‖ flags ‖ data_hash )
```

`data_hash` is itself `SHA-256(original data)`. Binding the fields this way
means a timestamp, expiry, anti-rollback counter, or algorithm cannot be
edited after signing without invalidating the signature.

## 2.6 Signing Process

1. Compute `SHA-256(input data)` → `data_hash[32]`
2. Compute `key_id = SHA-256(public_key)[0..7]`
3. Sign `metadata_hash` with the private key (Ed25519 or ECDSA P-384)
4. Populate every `NEB_SIG_BLOCK` field, including `commit_marker`
5. Return the 160-byte block; the caller appends it to the data

**Signing binds:** data hash + timestamp + key_id + security_version +
expiration + flags + algorithm.

## 2.7 Verification Process

Verification proceeds in this strict order; the first failure returns
immediately.

| # | Check | Failure code |
|---|-------|--------------|
| 1 | `commit_marker == 0x4E454253` | `NEB_SIG_BAD_COMMIT` |
| 2 | `algorithm` is a supported ID | `NEB_SIG_BAD_ALGORITHM` |
| 3 | Recompute `SHA-256(data)`, compare to `data_hash` (constant-time) | `NEB_SIG_BAD_CHECKSUM` |
| 4 | `key_id` matches the expected key | `NEB_SIG_KEY_UNTRUSTED` |
| 5 | Key not in the revoked list, and `flags & REVOKED` clear | `NEB_SIG_KEY_REVOKED` |
| 6 | `expiration == 0` or `current_time <= expiration` | `NEB_SIG_SIG_EXPIRED` |
| 7 | `current_time <= timestamp + max_sig_lifetime` | `NEB_SIG_MAX_LIFETIME` |
| 8 | `security_version >= min_security_version` | `NEB_SIG_ROLLBACK` |
| 9 | Verify the signature over `metadata_hash` | `NEB_SIG_BAD_SIGNATURE` |
| — | All checks passed | `NEB_SIG_OK` |

Argument/parameter failures at entry return `NEB_SIG_ERROR`.

### 2.7.1 Result codes — `NEB_SIG_RESULT` (`neb_sign.h`)

| Code | Name |
|------|------|
| 0 | `NEB_SIG_OK` |
| -1 | `NEB_SIG_ERROR` |
| -2 | `NEB_SIG_BAD_COMMIT` |
| -3 | `NEB_SIG_BAD_ALGORITHM` |
| -4 | `NEB_SIG_BAD_CHECKSUM` |
| -5 | `NEB_SIG_KEY_REVOKED` |
| -6 | `NEB_SIG_KEY_UNTRUSTED` |
| -7 | `NEB_SIG_KEY_EXPIRED` |
| -8 | `NEB_SIG_SIG_EXPIRED` |
| -9 | `NEB_SIG_ROLLBACK` |
| -10 | `NEB_SIG_BAD_SIGNATURE` |
| -11 | `NEB_SIG_NOT_SIGNED` |
| -12 | `NEB_SIG_TAMPERED` |
| -13 | `NEB_SIG_VERSION_MISMATCH` |
| -14 | `NEB_SIG_MAX_LIFETIME` |

### 2.7.2 Result codes — `NEB_VERIFY_RESULT` (`neb_verify.h`, freestanding)

This is a **separate enum** with its own numbering. Do not conflate the two.

| Code | Name |
|------|------|
| 0 | `NEB_VERIFY_OK` |
| -1 | `NEB_VERIFY_ERROR` |
| -2 | `NEB_VERIFY_BAD_COMMIT` |
| -3 | `NEB_VERIFY_BAD_ALGORITHM` |
| -4 | `NEB_VERIFY_BAD_CHECKSUM` |
| -6 | `NEB_VERIFY_KEY_UNTRUSTED` |
| -7 | `NEB_VERIFY_SIG_EXPIRED` |
| -8 | `NEB_VERIFY_ROLLBACK` |
| -10 | `NEB_VERIFY_BAD_SIGNATURE` |
| -11 | `NEB_VERIFY_NOT_SIGNED` |
| -12 | `NEB_VERIFY_TAMPERED` |

## 2.8 Anti-Rollback, Expiration, Lifetime

* **Anti-rollback** — `security_version` is a monotonic 16-bit counter in
  each signature block. Verification rejects any file whose
  `security_version < min_security_version`. Maximum value: **65535**.
* **Expiration** — 64-bit unix epoch. `0` disables the check. Otherwise the
  file is rejected when `current_time > expiration`.
* **Max lifetime** — `current_time <= timestamp + max_sig_lifetime`. When
  `max_sig_lifetime` is 0, `NEB_SIG_MAX_LIFETIME_DEFAULT`
  (365 days = `31536000` s) applies.

## 2.9 Algorithm Policy

Both verifiers validate the block's `algorithm` field against a fixed
allow-list and reject anything else with `NEB_SIG_BAD_ALGORITHM` /
`NEB_VERIFY_BAD_ALGORITHM`:

* **Host path** (`neb_verify_signature`) — Ed25519 and ECDSA P-384 accepted.
* **Boot path** (`neb_verify_nbm`, freestanding) — the signature block
  accepts Ed25519 or ECDSA P-384, but the loader only ever verifies against
  the embedded Ed25519 key (§2.10), so ECDSA never reaches boot acceptance.

There is no per-call policy struct: the policy knobs (current time,
version floor, revocation list) are explicit parameters of
`neb_verify_signature()` (§2.7, §2.8).

## 2.10 Key Management

On-disk keys live per file format under `security/key-management/` (see
"Key material locations" below). Two runtime mechanisms bear on keys:

### Revocation

There is no runtime key table. Verification takes a caller-supplied
revocation list (`revoked_ids[][NEB_KEY_ID_SIZE]`, `revoked_count`, where
a key id is `SHA-256(pubkey)[0..7]`, §2.6) and rejects any block whose
`key_id` appears in it, or whose `REVOKED` flag (bit 1, §2.4) is set.
Rotation is therefore: sign with the new key, and pass the old key's id
in the revocation list from then on.

### Embedded boot-time trusted key

Boot-time verification uses a single embedded Ed25519 public key
(`security/neb_verify.c`):

```c
static const uint8_t TRUSTED_PUBKEY[32] = {
    0xcf, 0x5c, 0x3d, 0x0e, 0xc3, 0x6d, 0xa7, 0x76,
    0xb0, 0x46, 0xf7, 0x48, 0xa3, 0x1f, 0x71, 0x12,
    0xc2, 0x01, 0x81, 0x75, 0x90, 0x4d, 0x28, 0xd2,
    0xdd, 0x57, 0xd9, 0x47, 0x2e, 0xec, 0x9e, 0xc5
};
```

### Key material locations

| Purpose | Path |
|---------|------|
| Ed25519 private key | `security/key-management/security/nbm/keys/signing.priv.pem` (mode 0600) |
| Ed25519 public key | `security/key-management/security/nbm/keys/signing.pub.pem` |
| Encryption master key | `security/key-management/encryption/nbm/keys/encryption.key` |

Keys are organised by **file format**, not by tool or by individual
file: `security/key-management/security/nbm/` owns the one Ed25519 pair
that signs *every* `.nbm`, `security/key-management/encryption/nbm/` the
one AES-256 master key that encrypts *every* `.nbm`. Each folder holds
the key material in `keys/` and the code that generates it in `tools/`,
which `nbm-sign -keygen` / `nbm-encrypt -keygen` link — so
`boot/nbm/tools/` contains neither keys nor keygen code. Further
formats (`.ncfg`, …) get their own sibling folders when their
tools gain key generation; `nbm` and `nbt` exist today (the `.nbt`
pair lives in `security/nbt/`, keyed by format like everything
else). See `security/key-management/README.md`.

The Ed25519 public half must equal the bootloader's embedded `TRUSTED_PUBKEY`
(`security/crypto/verification/src/neb_verify.c`); `make -C boot/nbm test` asserts this
invariant on every run. The AES master key is mirrored into
`security/crypto/encryption/include/neb_enc_key.h` for the bootloader's decrypt path.

`boot/nebuloader/Makefile` runs `scan-keys`
(`tools/scan_private_key.sh`) to assert no private key has
leaked into a build artifact.

## 2.11 Freestanding Ed25519 (boot-time)

The bootloader verifies with a ref10/SUPERCOP Ed25519 implementation that
has no OpenSSL dependency:

* Field arithmetic: 10 × `int32` (radix-2^25.5)
* Point operations: extended coordinates (`ge_scalarmult_base`,
  `ge_double_scalarmult_vartime`)
* Precomputed base table for the generator point
* Streaming SHA-512 for message hashing (no size limit)
* Constant-time operations throughout

**Verification equation:**

```
pack(-[h]A + [s]B) == R
where h = SHA-512(R ‖ pubkey ‖ metadata_hash)
```

Freestanding sources: `security/ed25519.c`, `sha256.c`, `sha512.c`,
`neb_verify.c`, `precomp_data.h` (the live precomputed base-point table,
included by `ed25519.c`). They are compiled into `libnbmcrypto.a`, which
links into `nebuloader.efi`.

## 2.12 ECDSA P-384 (host-only)

Available at build/deploy time through OpenSSL 3.x:

* P-384 prime field arithmetic (6 × `uint64` limbs)
* Jacobian point operations
* Scalar arithmetic mod `n`
* Full ECDSA verify

Sizes: private key 48 B, public key 97 B, signature ≤ 96 B.

Host entry points:

```c
int neb_sign_data_ecdsa_p384(...);
int neb_verify_signature_ecdsa_p384(...);
```

## 2.13 Memory Protection

* All cryptographic key material is zeroed after use
  (`neb_secure_zeroize()`, backed by `explicit_bzero` where available)
* Constant-time comparison for all security-critical operations
  (`neb_consttime_memcmp()`)
* No heap allocation in freestanding code
* Stack-based buffers only in the boot path; no global mutable state

## 2.14 Security Properties

1. **Key revocation** — key ids in the caller's revocation list (or a
   signature carrying the `REVOKED` flag) are rejected immediately
2. **Key rotation** — sign with the new key and pass the old key's id in
   the revocation list; old signatures keep verifying or failing exactly as
   the list dictates
3. **Anti-rollback** — `security_version` is checked against a monotonic
   floor at verification
4. **Maximum lifetime** — signatures expire after a configurable duration
5. **Tamper detection** — any modification to signed data or the signature
   block is detected
6. **512-bit flip resistance** — all single-bit flips in the signature are
   detected
7. **Private key never on disk image** — only public keys are stored on disk

## 2.15 APIs

### Verification (freestanding, `neb_verify.h`)

```c
void neb_verify_init(void);

/* Simple verification */
NEB_VERIFY_RESULT neb_verify_nbt (const uint8_t *data, size_t size);
NEB_VERIFY_RESULT neb_verify_nbm (const uint8_t *data, size_t size);
NEB_VERIFY_RESULT neb_verify_ncfg(const uint8_t *data, size_t size);
NEB_VERIFY_RESULT neb_verify_efi (const uint8_t *data, size_t size);

/* Embedded trust anchors (one Ed25519 key per file format) */
const uint8_t *neb_verify_trusted_pubkey(void);      /* .nbm/.ncfg/.efi */
const uint8_t *neb_verify_nbt_trusted_pubkey(void);  /* .nbt            */

const char *neb_verify_result_str(NEB_VERIFY_RESULT result);
```

### Generic signing (host, `neb_sign.h`)

```c
int neb_consttime_memcmp(const void *a, const void *b, size_t len);
void neb_secure_zeroize(void *ptr, size_t len);
void neb_compute_key_id(const uint8_t *key, size_t key_len, uint8_t key_id_out[8]);

int neb_sign_data(
    const uint8_t *data, size_t data_len,
    const uint8_t *private_key, size_t privkey_len,
    uint16_t key_version, uint16_t security_version,
    uint64_t max_lifetime, uint16_t flags,
    NEB_SIG_BLOCK *sig_out);

int neb_verify_signature(
    const uint8_t *data, size_t data_len,
    const NEB_SIG_BLOCK *sig,
    const uint8_t *public_key, size_t pubkey_len,
    const uint8_t revoked_ids[][NEB_KEY_ID_SIZE], int revoked_count,
    uint16_t min_security_version,
    uint64_t max_sig_lifetime, uint64_t current_time);

int neb_sig_block_validate(const NEB_SIG_BLOCK *sig);
int neb_fips_init(void);
int neb_fips_self_test(void);
```

## 2.16 Tools

Two security CLIs ship, both builder-only: **`nbm-sign`** and
**`nbm-verify`**. Neither can be reached from `nebuloader.efi`.

| Tool | Location | Purpose |
|------|----------|---------|
| `nbm-sign` | `boot/nbm/tools/nbm-sign/` (multi-file) | Sign a `.nbm` → image + 160-byte `NEB_SIG_BLOCK` |
| `nbm-verify` | `boot/nbm/tools/nbm-verify/` (multi-file) | Verify the `NEB_SIG_BLOCK`, or the internal `mknbm` seal (`-internal`) |

`nbm-sign` accepts `.nbm` files only: NBT, NCFG, NVTX and EFI images are
rejected, and there are **no `--nvtx` / `--ncfg` / `-raw` partial-sign
modes** — the Ed25519 signature always covers the whole image region
(`[0, image_size)`, §2.2).

```bash
nbm-sign -in <file.nbm> [-out <file.nbm>] -key <privkey.pem> [-keyver <n>] [-secver <n>]
nbm-sign -keygen <basename>       # <basename>.priv.pem (0600) + <basename>.pub.pem

nbm-verify <file.nbm> [-key <pubkey.pem>] [-internal] [-v]
```

| Flag | Tool | Effect |
|------|------|--------|
| `-key` | nbm-sign | Ed25519 private key (PKCS#8 PEM); **required**, no default path |
| `-keygen` | nbm-sign | Generate a key pair at `<basename>.priv.pem` / `.pub.pem` |
| `-keyver` / `-secver` | nbm-sign | Values stamped into the block (checked against the min floor at verification) |
| `-key` | nbm-verify | Explicit public key; **replaces** the embedded anchor |
| `-internal` | nbm-verify | Verify `mknbm`'s internal seal instead (requires `-key`) |
| `-v` | both | Verbose per-check output |

By default `nbm-verify` runs the bootloader's own verifier
(`neb_verify_nbm()` against the embedded `TRUSTED_PUBKEY`), so a PASS means
`nebuloader.efi` will accept the image. An existing valid `NEB_SIG_BLOCK` is
replaced rather than stacked (re-signing is idempotent); a trailer that
matches the commit marker but not the hash is a hard error (modified after
signing). Exit status: 0 = pass, 1 = fail, 2 = usage/I-O error.

## 2.17 Constraints

| Parameter | Limit |
|-----------|-------|
| Signature block size | 160 bytes |
| Max key name | 63 characters |
| Ed25519 message size | Unlimited (streaming SHA-512) |
| ECDSA P-384 message size | Unlimited (streaming SHA-384) |
| Anti-rollback maximum version | 65535 |
| Trusted keys | 16 |
| Revoked keys | 32 |
| Audit entries | 64 |
| Default max signature lifetime | 365 days |

## 2.18 Build

```bash
make -C boot/nbm all       # libnbm.a + libnbmcrypto.a + mknbm + nbm-* tools
make -C boot/nbm test      # single master test binary (boot/nbm/tests/test_nbm.c)
make -C boot/nbm install   # copy mknbm into the project tools/ directory
```

**Dependencies:** OpenSSL 3.x (`libssl`, `libcrypto`), GCC with
`-std=c17` or later.

---

# Part 3 — Encryption

## 3.1 Key Hierarchy

```
Master Key (32 bytes, random)
  │
  ├─ HKDF-SHA256(salt, key_id ‖ file_type ‖ flags)
  │   = File Key (32 bytes, per-file)
  │
  └─ AES-256-GCM(nonce, File Key, plaintext)
      = Ciphertext + 16-byte GCM Tag
```

A different file type derives a different key from the same master key, so a
compromised NBM key does not unlock the EFI key.

## 3.2 Encrypted File Layout

Files are encrypted as a whole, including any signature they carry:

```
+---------------------------+
| NEB_ENC_HEADER (64 B)     |
+---------------------------+
| Ciphertext (variable)     |
+---------------------------+
| GCM Tag (16 B)            |
+---------------------------+
```

## 3.3 `NEB_ENC_HEADER` (64 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `"NBEN"` (`0x4E45424E`) |
| 0x04 | 2 | version | Format version (`1`) |
| 0x06 | 2 | algorithm | `1` = AES-256-GCM |
| 0x08 | 8 | key_id | `SHA-256(master_key)[0..7]` |
| 0x10 | 12 | nonce | Random GCM nonce |
| 0x1C | 4 | plaintext_size | Original file size |
| 0x20 | 4 | ciphertext_size | Encrypted data size |
| 0x24 | 2 | tag_size | `16` |
| 0x26 | 2 | file_type | See §3.4 |
| 0x28 | 2 | flags | See below |
| 0x2A | 2 | reserved | Zero |
| 0x2C | 16 | reserved2 | Zero |

Header flags:

| Bit | Name | Meaning |
|-----|------|---------|
| 0 | `NEB_ENC_FLAG_SIGNED` | A `NEB_SIG_BLOCK` is appended |
| 1 | `NEB_ENC_FLAG_COMPRESSED` | Data was compressed before encryption |

Constants: `NEB_ENC_MAGIC = "NBEN"`, `NEB_ENC_VERSION = 1`,
`NEB_ENC_HEADER_SIZE = 64`, `NEB_ENC_EXTENSION = ".enc"`.

## 3.4 File Type Isolation

| File type | Value | HKDF info string | Description |
|-----------|-------|------------------|-------------|
| `NEB_ENC_FILE_NBM` | 0x01 | `"Nebulon-NBM-FileKey"` | Boot modules |
| `NEB_ENC_FILE_EFI` | 0x02 | `"Nebulon-EFI-FileKey"` | nebuloader.efi |
| `NEB_ENC_FILE_KERNEL` | 0x03 | `"Nebulon-KRN-FileKey"` | Kernel |
| `NEB_ENC_FILE_ANY` | 0xFF | — | Wildcard for "encrypt anything" filters |

> `NEB_ENC_FILE_KERNEL` is a **file-type selector** for this encryption
> layer — "which file should be encrypted". It is not an NBM module class
> and does not imply that NBM ever carries a kernel. See the Preface.

## 3.5 HKDF-SHA256 (RFC 5869)

1. Extract: `PRK = HMAC-SHA256(salt, master_key)`
2. Expand: `FileKey = HMAC-SHA256(PRK, info ‖ counter)`

The info string is the per-file-type value from §3.4.

## 3.6 AES-256-GCM (NIST SP 800-38D)

| Parameter | Value |
|-----------|-------|
| Key | 256 bits (from HKDF) |
| Nonce | 96 bits (random, per file) |
| Authentication tag | 128 bits |
| Associated data | none |

## 3.7 Master Key File (`NEB_ENC_KEYFILE`, 114 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `"NBKM"` |
| 0x04 | 2 | version | Key file version (`1`) |
| 0x06 | 2 | algorithm | Key derivation algorithm |
| 0x08 | 2 | key_size | `32` |
| 0x0A | 8 | key_id | `SHA-256(master_key)[0..7]` |
| 0x12 | 32 | salt | HKDF salt |
| 0x32 | 32 | master_key | Master key (plaintext) |
| 0x52 | 16 | tag | Reserved, zero-filled |
| 0x62 | 16 | reserved | Reserved, zero-filled |

## 3.8 Freestanding Encryption (boot path)

All pure C, no heap, no stdlib:

| Module | File | Description |
|--------|------|-------------|
| AES-256 core | `encryption/aes256.c` | S-box, key expansion (14 rounds, 240-byte expanded key), CTR mode for GCM |
| GCM | `encryption/gcm.c` | GHASH over GF(2^128), bit-by-bit multiplication, constant-time tag verify, one-shot and streaming APIs |
| HKDF-SHA256 | `encryption/hkdf.c` | Extract + expand over HMAC-SHA256, using `security/sha256.c` |
| Key management | `encryption/neb_enc_boot.c` | Boot-time key context and decrypt entry point |

Boot-time decryption:

```
1. Read the encrypted file from the ESP
2. Validate NEB_ENC_HEADER (magic, version, sizes)
3. Derive the file key: HKDF(master_key, key_id, file_type)
4. Decrypt: AES-256-GCM(file_key, nonce, ciphertext, tag)
5. Verify the tag (constant-time)
6. Return plaintext
```

## 3.9 Host-Side Tools

Only **two** encryption CLIs ship; both are NBM-only and built by
`make -C boot/nbm`:

| Tool | Location | Purpose |
|------|----------|---------|
| `nbm-encrypt` | `boot/nbm/tools/nbm-encrypt/` (multi-file) | Encrypt a `.nbm` → `.nbm.enc` |
| `nbm-decrypt` | `boot/nbm/tools/nbm-decrypt/` (multi-file) | Decrypt a `.nbm.enc` → `.nbm` |

```bash
# Generate a random master key file
nbm-encrypt -keygen <keyfile>

# Encrypt a single file (writes <file>.nbm.enc)
nbm-encrypt -key <keyfile> file.nbm

# Encrypt every .nbm under a directory
nbm-encrypt -key <keyfile> -dir /path/to/nbm/ -r

# Decrypt a single file
nbm-decrypt -key <keyfile> file.nbm.enc

# Authenticate without writing (dry run)
nbm-decrypt -key <keyfile> -n file.nbm.enc
```

Common options: `-key <file>`, `-keygen <file>`, `-dir <dir>`, `-r`
(recursive), `-v` (verbose), `-n` (dry run), `-h` (help).

Inputs must be `.nbm` (decrypt: `*.nbm.enc`): NBT, NCFG, NVTX, NKR and EFI
images are rejected — encryption never applies to them. Both tools link only
the host encryption code plus OpenSSL, never `libnbm.a` or
`libnbmcrypto.a`, so no signing code is reachable through them. The
encryption checks run inside the master suite (`make -C boot/nbm test`).

## 3.10 Security Properties

| Property | Mechanism |
|----------|-----------|
| Confidentiality | AES-256-GCM encryption |
| Integrity | GCM authentication tag |
| Key isolation | Per-file keys via HKDF info strings |
| Anti-tampering | Constant-time tag verification |
| Memory safety | Key material zeroed after use |
| Boot security | Freestanding decryption, no OS dependency |
| Fail-closed | Unauthenticated plaintext wiped on tag failure |

## 3.11 Constraints

| Parameter | Limit |
|-----------|-------|
| Max file size | 4 GB |
| Master key size | 32 bytes |
| HKDF max output | 8160 bytes |
| PBKDF2 iterations | 100,000 |
| GCM tag size | 16 bytes |
| GCM nonce size | 12 bytes |
| Keyfile size | 114 bytes |
| Encrypted header size | 64 bytes |

## 3.12 Current Implementation Status and Limitations

The older limitations text in this section is obsolete and is replaced by this source-verified status:

1. **Boot-time NBM decryption is wired into Nebuloader.** `boot/nebuloader/src/nbm.c` requires an NBEN container, rejects plaintext fallback, obtains the key and salt from TPM NV, authenticates/decrypts AES-256-GCM, verifies the external NEB signature and enforces the TPM security version before handing plaintext to the NBM parser.
2. **The TPM key release path exists.** `boot/nebuloader/core/tpm.c` reads the 64-byte key+salt payload from NV index `0x01800001` under a SHA-256 PCR 7 policy. NV index `0x01800002` is the monotonic security-version counter.
3. **The current key is not per-device unique.** The NBKM input used by the packager and provisioning script is a shared development key file. Writing the same key material into separate TPMs does not make the master key unique per installation.
4. **The kernel payload is not currently encrypted.** NKRN is signed and verified by boot-side code, but the current CI image stages it as a signed plaintext payload on NXFS.
5. **Physical TPM and production Secure Boot validation remain outstanding.** QEMU+swtpm exercises the vTPM integration but is not physical hardware assurance.
6. **NBEN header AAD is not currently used.** The GCM API is called with no associated data. The header is checked structurally, but immutable header fields should be bound as AAD in a versioned format revision.

See `boot/SECURITY-HARDENING-PLAN.md` for the current completion gates.
 
## 3.13 Build

```bash
make -C boot/nbm all    # libnbm.a + libnbmcrypto.a + mknbm + nbm-encrypt/nbm-decrypt
make -C boot/nbm test   # master test suite (encryption round-trips included)
```

---

# Part 4 — Build, Sign, Encrypt and Validate

This part replaces older operational instructions in this specification. Current source paths and commands were checked against the Makefiles and CI workflow on 2026-12-06.

## 4.1 Build order

From the repository root:

```sh
make -C boot/nbm clean all
make -C boot/nbt clean all
make -C boot/ncfg clean all
make -C boot/nba clean all
make -C boot/nebuloader clean all
```

NBM builds the shared `libnbmcrypto.a` archive from `security/crypto/`; the format tools and Nebuloader consume it.

## 4.2 Sign NBM modules

`sign-modules` signs and verifies both normal and recovery NBM build outputs:

```sh
make -C boot/nbm sign-modules
```

This target does **not** encrypt the files.

## 4.3 Encrypt normal and recovery NBM files

The UEFI loader requires NBEN containers and rejects plaintext NBM files:

```sh
boot/nbm/build/bin/nbm-encrypt \
  -key security/key-management/encryption/nbm/keys/encryption.key \
  boot/nbm/build/bin/Nebulon_OS.nbm \
  /path/to/esp/EFI/NEBULON/manifest/{GUID}.nbm

boot/nbm/build/bin/nbm-encrypt \
  -key security/key-management/encryption/nbm/keys/encryption.key \
  boot/nbm/build/bin/Recovery.nbm \
  /path/to/esp/EFI/NEBULON/manifest/Recovery.nbm
```

The ESP filename may retain the `.nbm` extension; the NBEN header determines the on-disk representation.

## 4.4 Package Stage-2

Build the host packer:

```sh
make -C boot/nebuloader efi-pack
```

Usage:

```sh
boot/nebuloader/build/bin/efi-pack \
  <authenticode-signed-nebuloader.efi> \
  <output-NBEN-container> \
  <nebuloader-ed25519-private-key.pem> \
  <NBKM-encryption-key-file>
```

The packer appends the Nebulon Ed25519 signature and encrypts the signed PE image as an EFI-type NBEN container. The transferer decrypts, verifies the detached signature and passes the recovered PE to UEFI `LoadImage`.

The current packer uses the NBM Ed25519 signing identity; a dedicated Stage-2 identity is not yet implemented.

## 4.5 Local deploy targets are not secure

The current `make -C boot/nbm deploy` target runs `sign-modules` but copies plaintext signed NBMs to the ESP. The current `make -C boot/nebuloader deploy` target copies the raw plaintext Stage-2 PE. Both outputs are rejected by the encrypted-only runtime.

Do not use these convenience targets as a secure deployment path until they are fixed. The CI workflow encrypts NBM payloads with `nbm encrypt`, builds device-bound envelopes with the dedicated `nbde` tool, and packages Stage-2 through the universal `nebuloader stage2 build` command.

## 4.6 Test suites

```sh
make -C boot/nbm test
make -C boot/nbt test
make -C boot/ncfg test
make -C boot/nba test
```

The full UEFI integration path is `.github/workflows/boot-qemu.yml`. It uses OVMF Secure Boot, swtpm, PCR7 key provisioning, a 25 GiB GPT image, QEMU boot-to-kernel checks, PCR readback and recovery cold reboot.

## 4.7 Disk image

The current workflow builds a sparse 25 GiB GPT image with a 512 MiB FAT32 EFI System Partition and the remaining usable space formatted as NXFS. It uploads the image as the `nebulon-system-25GiB` artifact only after a successful run.

The CI vTPM and temporary Secure Boot certificate are test facilities, not production trust anchors.


## Device-bound packaging (NBDE)

The universal `nbm` executable owns NBM packaging and calls the shared NBDE implementation in `crypto/encryption/`.

```sh
nbm package --payload-nben module.nben --keyfile module.nbkm \
  --device-public-key device-wrapping-public.pem --output module.nbde
```

This command accepts only NBEN v2 payloads tagged as NBM. EFI payloads are rejected. The freestanding NBDE header/container code is part of the existing `crypto/build/lib/libnebcrypto.a`; RSA-3072 OAEP-SHA256 wrapping and atomic file I/O are host-only shared support under `crypto/encryption/host/`.
