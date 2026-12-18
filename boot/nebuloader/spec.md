# Nebuloader Specification

**Implementation snapshot:** 2026-12-18  
**Scope:** x86_64 UEFI transferer and Stage-2 boot manager.

This specification describes the current source layout and runtime contract. The authoritative operational sequence and current gaps are also recorded in `boot/Boot-flow.md` and `boot/SECURITY-HARDENING-PLAN.md`.

## 1. Components

| Component | Source | Build output | Runtime role |
|---|---|---|---|
| Transferer | `core/transferer.c` | `build/BOOTX64.EFI` | Reads, decrypts and verifies Stage-2 |
| Nebuloader | `core/boot.c` plus `src/*.c` | `build/nebuloader.efi` | Boot selection and format orchestration |
| TPM integration | `core/tpm.c`, `include/neb_tpm.h` | Linked into both EFI images | PCR7 key release, rollback counter, PCR4 measurement |
| Stage-2 utility | `tools/nebuloader.c` | `build/bin/nebuloader` | Universal host tool; separate `sign`, `encrypt`, and `package` operations for EFI payloads |

## 2. Stage 1 — Transferer

**ESP path:** `EFI/BOOT/BOOTX64.EFI`

The transferer is intentionally not signed with Nebulon's detached Ed25519 format. It must still be signed with PE Authenticode by a certificate trusted by UEFI Secure Boot. Secure Boot disabled or an untrusted certificate means the chain has no authenticated first stage.

### Runtime sequence

1. Obtain the loaded-image handle and open the same ESP through Simple File System.
2. Read `EFI/NEBULON/nebuloader.efi` with a bounded file-size check.
3. Require a valid NBEN header, EFI file type, expected flags, zero reserved fields and exact ciphertext/plaintext size relationships.
4. Read the 32-byte master key and 32-byte HKDF salt from TPM NV index `0x01800001` using a SHA-256 PCR7 policy session.
5. Decrypt and authenticate AES-256-GCM using HKDF-SHA256-derived per-file key material.
6. Clear transient master-key, salt and derived-key buffers.
7. Verify the Nebulon Ed25519 detached signature using `neb_verify_efi()`.
8. Enforce the signed security version against TPM NV rollback counter `0x01800002`.
9. Strip the detached Nebulon signature trailer from the in-memory PE image.
10. Call UEFI `LoadImage()` and `StartImage()`.

No plaintext fallback exists. A missing TPM key, PCR policy failure, malformed header, failed GCM authentication, invalid signature or rollback rejection stops boot.

The CI workflow Authenticode-signs the transferer and the raw Stage-2 PE with a temporary certificate enrolled in temporary OVMF Secure Boot variables. This is test enrollment, not production firmware key enrollment.

## 3. Stage 2 — Nebuloader

**Deployed path:** `EFI/NEBULON/nebuloader.efi`  
**Deployed representation:** NBEN container, not the raw PE build output.

Nebuloader owns boot orchestration:

- Read and verify NBT before parsing entries.
- Resolve and verify the selected NCFG before parsing its boot policy.
- Enforce signed security versions and measure verified boot data.
- Verify NBA before decoding frames.
- Load only encrypted NBEN NBM files.
- Report boot failures through NVTX.

### Boot selection

The current implementation interprets NCFG `Boot` values as follows:

| Condition | Action |
|---|---|
| `Boot.fail >= 3` | Select recovery NBT entry (priority `-1`) |
| `Boot.boot = recovery` | Select recovery |
| `Boot.boot = special` | Resolve configured GUID in NBT; recursion is bounded |
| `Boot.boot = normal` or empty | Load the normal NBM selected by NBT |

The mutable `Boot.fail` field is outside the NCFG signed region and is CRC-refreshed after updates. CRC is not cryptographic authentication. Offline tampering of this state remains a hardening item.

## 4. NBM runtime boundary

`src/nbm.c` requires NBEN magic and a valid NBM encryption header. It rejects plaintext, wrong file type, invalid flags, non-zero reserved bytes and invalid lengths before allocating the plaintext buffer.

After TPM key release and AES-GCM authentication, it verifies the external NEB Ed25519 signature, enforces the TPM security version and measures the verified NBM in PCR4. The NBM library then parses and relocates the image. When the NBM internal `NBM_FLAG_SIGNED` flag is set, the internal Ed25519 signature is also verified.

## 5. TPM interface

| TPM item | Purpose |
|---|---|
| NV `0x01800001` | 32-byte AES master key + 32-byte HKDF salt |
| NV `0x01800002` | NBM security-version counter |
| NV `0x01800003` | Stage-2 security-version counter |
| NV `0x01800004` | NBT security-version counter |
| NV `0x01800005` | NCFG security-version counter |
| NV `0x01800006` | NBA security-version counter |
| NV `0x0180000A` | NKRN security-version counter |
| NV `0x0180000B` | NBDRV security-version counter |
| NV `0x01800008/09` | Monotonic boot attempts / successes |
| SHA-256 PCR7 | NV key-release and rollback policy |
| PCR4 | UEFI/Nebulon verified-image measurement |

Each signed artifact family has an independent TPM NV monotonic counter. The
NBM callback identifies NKRN and NBDRV explicitly, so kernel and driver versions
no longer share the NBM counter. Counters are provisioned per device and are
not reset during ordinary updates.

## 6. Build and package

```sh
make -C boot/nbm clean all
make -C boot/nbt clean all
make -C boot/ncfg clean all
make -C boot/nba clean all
make -C boot/nebuloader clean all
make -C boot/nebuloader host-tools
```

The raw `build/nebuloader.efi` output is not ready for the ESP. Use the three distinct host operations in order:

```sh
nebuloader sign raw.efi signed.efi signing-key.pem
nebuloader encrypt signed.efi payload.nben encryption-key.nbkm
nebuloader package --payload-nben payload.nben --keyfile encryption-key.nbkm \
  --device-public-key device-wrapping-public.pem --output nebuloader.efi
```

- `sign` accepts only an unsigned PE/COFF EFI image and appends one Nebulon Ed25519 signature trailer. It refuses already-signed input.
- `encrypt` accepts only a signed PE/COFF EFI image and emits NBEN v2 with artifact type EFI, while keeping the `.efi` extension.
- `package` accepts only NBEN v2 EFI payloads and emits the device-bound NBDE v1 envelope at the final `.efi` path. The file remains named `nebuloader.efi`; the NBDE header identifies the on-disk representation.

Each command performs only its named operation. NBM inputs are rejected by the Nebuloader commands; NBM packaging is exclusively `nbm package`. The NBDE format implementation lives in `crypto/encryption/` and the existing `libnebcrypto.a`; host-only RSA wrapping and file handling are shared under `crypto/encryption/host/`. There is no standalone `nbde` executable or `boot/nbde/` subsystem.

## 7. Build dependencies

The Nebuloader Makefile links:

- `libnbt.a`
- `libnbm.a`
- UEFI-compiled NVTX runtime
- `libnba.a`
- `libnebcrypto.a` and `libnebbootsec.a`
- GNU-EFI startup objects and libraries

Shared cryptographic primitives are produced by `crypto/`; boot-only policy and NBEN integration are produced by `boot/crypto/`.

UEFI and wrapper objects now emit GCC dependency files and the Makefile includes them. Header changes therefore trigger incremental rebuilds instead of silently retaining objects compiled against an older ABI.

## 8. Remaining production gates

- Production HSM-backed Stage-2 signing identity and physical TPM/Secure Boot validation; development Stage-2 and NBM trust domains are separate in the current key tree.
- Production firmware Secure Boot key enrollment and revocation lifecycle.
- Per-installation unique encryption key provisioning.
- PCR7 mismatch, TPM NV corruption and interruption/recovery negative tests.
- Physical TPM2 and physical Secure Boot validation.
- Authenticated mutable NCFG recovery state.
- A complete local installer that packages and installs both authenticated EFI stages and NBEN NBM artifacts, creates/repairs UEFI Boot####/BootOrder entries without disturbing other OS entries, and stages NXFS.
- End-to-end QEMU tests for Secure Boot disabled, PCR7 mismatch, TPM NV faults, and corrupted-metadata/recovery paths.


## 9. Artifact filename invariant

Encryption and device wrapping never rename an artifact. The ESP path remains `EFI/NEBULON/nebuloader.efi` for Stage-2 and the NBT-selected `.nbm` path for NBM. NBEN/NBDE are binary headers inside those files, not filename extensions. Host intermediate files used by the build retain `.efi` or `.nbm`; key material files retain `.nbkm`. The tools must not create deployed `.enc`, `.dec`, `.nben` or `.nbde` artifact names.
