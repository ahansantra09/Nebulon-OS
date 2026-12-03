# Nebuloader Specification

## Overview

The Nebuloader is a two-stage UEFI application pair responsible for
loading and executing Nebulon-OS boot modules. It follows the
Windows-style `BOOTX64.EFI` / `bootmgfw.efi` architecture:

- **Stage 1**: `BOOTX64.EFI` (Transferer) — thin shim
- **Stage 2**: `nebuloader.efi` (Nebuloader) — full boot logic

The Transferer and the raw Stage-2 build artifact are PE/COFF EFI images
for x86_64 UEFI. The deployed Stage-2 file is signed and then wrapped in
an `NBEN` AES-256-GCM payload; the Transferer restores the PE/COFF image
before calling `LoadImage()`.

## Transferer (`BOOTX64.EFI`)

### Purpose

Standard UEFI boot entry at `\\EFI\\BOOT\\BOOTX64.EFI`. It reads the
Stage-2 payload from `\\EFI\\NEBULON\\nebuloader.efi`, authenticates it,
and transfers control to it.

### Behavior

1. Obtains `EFI_LOADED_IMAGE_PROTOCOL` from its own image handle.
2. Opens `EFI_SIMPLE_FILE_SYSTEM_PROTOCOL` on the same device (ESP).
3. Reads the Stage-2 payload and validates the `NBEN` encrypted-file header.
4. Decrypts AES-256-GCM using the EFI file-type key derivation context.
5. Verifies the appended Ed25519 `NEB_SIG_BLOCK` against the embedded
   `TRUSTED_PUBKEY` using `neb_verify_efi()`.
6. Constructs an `EFI_DEVICE_PATH` for
   `\\EFI\\NEBULON\\nebuloader.efi`.
7. Calls `BS->LoadImage()` with the authenticated plaintext as
   `SourceBuffer`.
8. Calls `BS->StartImage()`.

The transferer does not display UI. It rejects missing, malformed,
unencrypted, unauthenticated, or undecryptable Stage-2 payloads without
modifying the ESP.

### Trust boundary

The transferer itself is not signed by Nebulon. It is only authenticated
when platform firmware enforces UEFI Secure Boot and trusts the signing key
for `BOOTX64.EFI`. Nebulon Secure Boot key enrollment/provisioning is not
yet implemented. If Secure Boot is disabled, the boot chain has no
authenticated root even though Stage 2 and subsequent boot artifacts are
verified. Do not describe the transferer as a self-authenticating root of
trust.

### Dependencies

- gnu-efi: `crt0-efi-x86_64.o`, `libgnuefi`, `libefi`
- `libnbmcrypto.a`: Ed25519/SHA verification and AES-256-GCM/HKDF decryption
- Host-side `efi-pack` signs the raw Stage-2 image and encrypts it as `NEB_ENC_FILE_EFI`.

### Build Output

| Artifact | Path | Size |
|---|---|---|
| `BOOTX64.EFI` | `\EFI\BOOT\BOOTX64.EFI` | ~60 KB |

---

## Nebuloader (`nebuloader.efi`)

### Purpose

Full Nebulon boot manager. Verifies and reads NBT (Ed25519,
fail-closed), resolves and verifies NCFG (`neb_verify_ncfg`,
fail-closed), validates boot configuration, loads and executes NBM
modules. Provides NVTX logging and NBA splash support: the `.nba`
animation is verified against `NBA_TRUSTED_PUBKEY` before a single
frame is decoded, and a bad or missing signature halts display with
`EFI_SECURITY_VIOLATION` (fail closed).

### Source Files

| File | Description |
|---|---|
| `core/boot.c` | Main `efi_main` entry, NBT/NCFG/NBM orchestration (an NCFG signature failure halts with `EFI_SECURITY_VIOLATION`; a missing/unparseable config stays soft) |
| `src/nbt.c` | NBT UEFI file I/O wrapper (verifies the `NEB_SIG_BLOCK` via `neb_verify_nbt` before parsing) |
| `src/nbm.c` | NBM load/execute wrapper |
| `src/ncfg.c` | NCFG read/write wrapper (`NcfgSetFailCount` increments `Boot.fail` in the mutable region only — never breaks the signature) |
| `src/nvtx_wrapper.c` | NVTX logging shim (`calloc`/`malloc`/`free`/`realloc` → `AllocatePool`) |
| `src/nba.c` | NBA splash display (reads `EFI/NEBULON/display` or the embedded blob, verifies the `NEB_SIG_BLOCK` via `neb_verify_nba` before decoding — fail closed) |
| `src/inflate.c` | Decompressor for compressed assets |

### Linked Libraries

| Library | Description |
|---|---|
| `libnbt.a` | NBT parsing/serialization |
| `libnbm.a` | NBM parsing/relocation/execution |
| `libnbmcrypto.a` | Freestanding Ed25519/SHA verification (`neb_verify_*`) |
| `libnvtx.a` | NVTX boot log writer |
| `libnba.a` | NBA parsing/validation (shared with the host tools) |

### NBM Context Setup

The nebuloader populates an `NBM_CONTEXT` before calling `nbm_main()`:

```c
typedef struct {
    EFI_HANDLE       ImageHandle;   // Original UEFI image handle
    EFI_SYSTEM_TABLE *SystemTable;  // EFI System Table pointer
    uint8_t          entry_id[16];  // NBT entry GUID bytes
    CHAR16           ncfg_path[128]; // Full NCFG file path (wide)
    NVTX_LOG_FN      NvtxLog;       // NVTX log callback (NULL-safe)
    NVTX_LOGFAIL_FN  NvtxLogFail;   // NVTX logfail callback (NULL-safe)
    NVTX_SHUTDOWN_FN NvtxShutdown;  // NVTX shutdown callback (NULL-safe)
} NBM_CONTEXT;
```

### Build Output

| Artifact | Path | Size |
|---|---|---|
| `nebuloader.efi` | `\EFI\NEBULON\nebuloader.efi` | ~145 KB |

---

## File Layout on EFI System Partition

```
\EFI\BOOT\BOOTX64.EFI              ← Transferer (Stage 1)
\EFI\NEBULON\nebuloader.efi        ← Nebuloader (Stage 2)
\EFI\NEBULON\nebulon.nbt           ← Nebulon Boot Table
\EFI\NEBULON\manifest\{GUID}.nbm   ← Boot module
\EFI\NEBULON\manifest\Recovery.nbm ← Recovery module
\EFI\NEBULON\Configuration\{GUID}.ncfg ← Boot configuration
\EFI\NEBULON\log\Boot.nvtx         ← NVTX boot log
```

## Build Flags

```
-ffreestanding -fshort-wchar -mno-red-zone -mno-mmx -mno-sse -mno-sse2
-fno-stack-protector -fno-stack-check -fno-asynchronous-unwind-tables
-fno-unwind-tables -fno-exceptions -fno-plt -fcf-protection=none
-fno-pie -fpic -Wall -Wextra -O2
```

## ABI

All UEFI calls go through gnu-efi's `uefi_call_wrapper()` (SysV → MS x64).

## Error Handling

Transferer: returns `EFI_STATUS` from `LoadImage`/`StartImage`.
Nebuloader: logs errors via NVTX; does not return on fatal errors.
