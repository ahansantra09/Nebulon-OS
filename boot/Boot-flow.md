# Nebulon OS Boot Flow

**Implementation snapshot:** 2026-12-18  
**Primary sources:** `boot/nebuloader/core/transferer.c`, `boot/nebuloader/core/boot.c`, `boot/nebuloader/core/tpm.c`, `boot/nebuloader/src/nbt.c`, `ncfg.c`, `nbm.c`, `nba.c`, and `boot/nbm/Nebulon_OS.c`.

This document records the implemented flow and separates it from unfinished production policy.

## 1. High-level chain

```text
UEFI firmware (Secure Boot enabled)
  |
  | Authenticode verifies BOOTX64.EFI against firmware db
  v
EFI/BOOT/BOOTX64.EFI  [Stage-1 transferer]
  |
  | Read NBDE type-2 Stage-2 from ESP
  | TPM2 PCR7-policy device-ID read + RSA-OAEP unwrap
  | AES-256-GCM authenticate + decrypt
  | Verify Nebulon Ed25519 NEB_SIG_BLOCK
  | Enforce security version
  | Strip detached trailer; UEFI LoadImage/StartImage
  v
EFI/NEBULON/nebuloader.efi  [Stage-2]
  |
  +--> verify NBT signature --> parse boot entries
  |
  +--> choose default/recovery/special entry
  |
  +--> verify NCFG signature + version --> parse boot policy
  |
  +--> verify NBA signature before decoding animation
  |
  +--> read NBEN-wrapped NBM
         |
         | reject plaintext / malformed header
         | TPM2 PCR7-policy key release
         | AES-256-GCM authenticate + decrypt
         | verify external Ed25519 NEB signature
         | enforce TPM security version
         | measure verified NBM in PCR4
         v
      NBM parser/loader
         |
         | verify internal NBM signature when SIGNED flag is set
         | validate/relocate/load module
         v
      Nebulon_OS NBM
         |
         | read NXFS partition
         | verify NKRN and NBDRV signatures
         | enforce security versions
         | extend PCR4 measurements
         | construct persistent driver list + boot context
         v
      ExitBootServices --> kernel entry
```

## 2. Stage 0 — UEFI firmware

The firmware discovers the removable-media path `EFI/BOOT/BOOTX64.EFI`.

The transferer is intentionally not signed with Nebulon's detached Ed25519 format. It is **not intended to be unsigned in the firmware sense**: UEFI Secure Boot must authenticate its PE/COFF Authenticode signature using a certificate trusted by firmware `db`. If Secure Boot is disabled or the signing certificate is not trusted, the first stage has no authenticated root.

The CI workflow generates a short-lived test certificate, enrolls it into a temporary OVMF Secure Boot variable store, signs the transferer and verifies it with `sbverify`. This validates the test chain, not production key enrollment.

## 3. Stage 1 — Transferer

**Source:** `boot/nebuloader/core/transferer.c`  
**Build output:** `boot/nebuloader/build/BOOTX64.EFI`  
**ESP path:** `EFI/BOOT/BOOTX64.EFI`

The transferer:

1. Obtains its loaded-image handle and opens the same device's Simple File System.
2. Reads `EFI/NEBULON/nebuloader.efi` with a bounded file-size check.
3. Requires an NBEN container with EFI file type, supported flags, zero reserved fields and exact size relationships.
4. Reads the 32-byte master key and 32-byte HKDF salt from TPM NV index `0x01800001` through a SHA-256 PCR 7 policy session.
5. Decrypts/authenticates the payload with AES-256-GCM and HKDF-SHA256. Key buffers are cleared after use.
6. Verifies the Nebulon Ed25519 detached signature with `neb_verify_efi()`.
7. Enforces the signed security version against TPM NV rollback index `0x01800002`.
8. Removes the Nebulon detached trailer from the in-memory PE image and calls UEFI `LoadImage()` and `StartImage()`.

Failure to read the TPM key, validate the NBEN header, authenticate GCM, verify the signature or satisfy rollback policy stops the chain. There is no plaintext Stage-2 fallback.

The UEFI `LoadImage()` call remains subject to firmware Secure Boot policy. CI Authenticode-signs the decrypted Stage-2 PE image as well as the transferer.

## 4. Stage 2 — Nebuloader

**Source:** `boot/nebuloader/core/boot.c` and `boot/nebuloader/src/`  
**Raw build output:** `boot/nebuloader/build/nebuloader.efi`  
**Deployed file:** NBDE v1 envelope containing a signed NBEN v2 payload, wrapped to the device TPM.

Nebuloader performs boot orchestration:

- Reads NBT, verifies its detached signature, then parses entries.
- Each NBT entry carries the complete absolute EFI System Partition path to its NBM (for example, `\\EFI\\NEBULON\\manifest\\{SYSTEM-GUID}.nbm`). The NBM loader opens that exact path without adding a prefix; recovery loading also obtains its path from the recovery NBT entry.
- Resolves the selected entry's NCFG path and verifies the NCFG signature before parsing policy.
- Enforces the signed security version and measures verified configuration data.
- Verifies the NBA signature before decoding or displaying animation data.
- Loads only NBDE v1 NBM envelopes containing NBEN v2 payloads; legacy NBEN-only and plaintext paths are rejected.
- Uses NVTX for structured boot events and public error reporting.

### Boot selection and recovery

The current boot code uses the NCFG Boot section for the requested mode, but TPM monotonic state is authoritative for failure recovery.

| Condition | Current behavior |
|---|---|
| TPM attempts minus TPM successes >= 3 | Select the recovery entry (NBT priority -1) |
| Boot.boot = recovery | Select recovery explicitly |
| Boot.boot = special | Resolve the configured GUID in NBT, bounded by maximum recursion depth |
| Boot.boot = normal or empty | Load the selected normal NBM |

Recovery selection uses the TPM attempt/success counters. In addition, `boot_recovery_standalone()` loads the fixed `\\EFI\\NEBULON\\manifest\\Recovery.nbm` path directly when NBT is missing, malformed, invalidly signed, or cannot supply a recovery entry. This path does not parse or depend on NBT/NCFG. The recovery NBM still passes through the normal encrypted NBDE/NBEN loader, signature verification, TPM anti-rollback and PCR4 measurement. It resets the pending boot-failure state and requests a cold reboot; failure to authenticate/load recovery is fail-closed.

Recovery authority is held in TPM monotonic NV counters: BootAttempts at 0x01800008 and BootSuccesses at 0x01800009. Nebuloader increments attempts before NBM loading. After all kernel payloads are verified and the kernel handoff is ready, the normal NBM calls the Stage-2 TpmRecordBootSuccess callback before ExitBootServices. Recovery uses the same callback to clear pending attempts before cold reboot.

NCFG Boot.fail remains a mutable display/cache mirror and is not trusted to force or suppress recovery. Editing or replaying the NCFG file cannot roll back the TPM counters. Kernel failures after ExitBootServices are not yet counted; that requires the postponed kernel TPM driver.

## 5. NBM loading

**Source:** `boot/nebuloader/src/nbm.c` and `boot/nbm/src/`.

The current NBM loader explicitly requires:

- NBDE v1 magic, artifact type 1, valid 64-byte header and exact payload size.
- Matching device key ID read from PCR 7-protected TPM NV index 0x01800007.
- TPM RSA-3072 OAEP-SHA256 unwrap using the non-exportable device key under PCR 7 policy.
- Valid NBKM v1 structure and key ID.
- NBEN v2 header, NBM file type, expected flags, zero reserved bytes and valid size bounds.
- Successful AES-256-GCM authentication and exact plaintext length.
- A valid external Ed25519 NBM signature.
- An accepted TPM security version.
- PCR 4 measurement of the verified NBM.

Plaintext NBM files are rejected. There is no fallback path.

The NBM library separately checks its internal signature when the NBM header declares `NBM_FLAG_SIGNED`; the external NEB signature is verified by Nebuloader before `nbm_load()`.

## 6. Kernel and driver payload verification

**Source:** `boot/nbm/Nebulon_OS.c`.

The NBM reads the NXFS system partition and verifies the detached signatures of the kernel payload and driver payloads before using them. It also enforces their security versions and measures verified payloads through the NBM context TPM callbacks. The kernel and driver source trees are outside this boot-only workstream; the boot-side verification boundary is in scope.

The CI workflow signs the NKRN image and 24 NBDRV images, verifies them, performs tamper checks, then stages them in NXFS. It checks that the boot handoff includes 24 driver entries and that the kernel reports 24 successful driver verifications.

## 7. TPM indices and PCR use

| TPM object | Current use |
|---|---|
| NV `0x01800001` | 64-byte payload: 32-byte AES master key followed by 32-byte HKDF salt |
| NV `0x01800001` | 64-byte master-key + HKDF-salt payload |
| NV `0x01800002` | NBM security-version counter |
| NV `0x01800003` | Stage-2 security-version counter |
| NV `0x01800004` | NBT security-version counter |
| NV `0x01800005` | NCFG security-version counter |
| NV `0x01800006` | NBA security-version counter |
| NV `0x01800007` | TPM-resident device private key / device-key object |
| NV `0x01800008/09` | Boot-attempt / boot-success counters |
| NV `0x0180000A` | NKRN security-version counter |
| NV `0x0180000B` | NBDRV security-version counter |
| NV `0x0180000C` | Reserved/provisioned boot security state |
| SHA-256 PCR 7 | PolicyRead/PolicyWrite authorization for protected NV objects |
| PCR 4 | UEFI image and Nebulon verified-image measurements |

Each signed artifact family has an independent TPM NV monotonic counter. Kernel and driver versions are not coupled to the NBM counter. Boot attempts and successful boots use separate TPM NV counters; mutable NCFG failure metadata is only a cache/display mirror.

QEMU uses OVMF plus swtpm. This is a vTPM test environment; it does not provide the same isolation as a physical TPM against a hostile hypervisor or host.

## 8. ESP and NXFS layout

```text
EFI System Partition (FAT32)
└── EFI/
    ├── BOOT/
    │   └── BOOTX64.EFI
    └── NEBULON/
        ├── nebuloader.efi       NBEN encrypted container
        ├── nebulon.nbt          signed boot table
        ├── manifest/
        │   ├── {GUID}.nbm       NBEN encrypted container
        │   └── Recovery.nbm     NBEN encrypted container
        ├── Configuration/
        │   └── {GUID}.ncfg      signed configuration
        ├── display              signed NBA data, when deployed
        └── log/
            └── Boot.nvtx

NXFS system partition (N:)
└── Nebulon/
    └── System32/
        ├── nbkrnl.nkrn           signed kernel payload
        └── drivers/
            └── *.nbdrv           signed driver payloads
```

The CI disk is 10 GiB raw GPT, with a 512 MiB FAT32 ESP and the remaining usable space assigned to NXFS. The partition-2 GUID is derived from the normal NBT entry as implemented by the workflow.

## 9. Local deployment boundary

There is currently no `deploy` target in the Nebuloader or NBM Makefiles. NBM packaging is provided by `boot/nbm/deploy.sh`: it signs and encrypts normal and recovery modules, then device-wraps them when `DEVICE_PUBLIC_KEY` is supplied. The CI workflow performs the full device-bound staging sequence.

Nebuloader exposes the host `nebuloader sign`, `encrypt`, and `package` operations, but there is not yet a single supported local installer command that provisions the firmware variables, installs both stages, and preserves an existing UEFI boot configuration. Do not treat a raw Makefile copy or a hand-copied EFI binary as a secure installation.

## 10. Validation evidence and limitations

The latest verified installed-image run is [run #288](https://github.com/ahansantra09/Nebulon-OS/actions/runs/50254199042), commit `a445edea`. It completed the clean build and shared cryptography tests, 10 GiB GPT image verification, OVMF Secure Boot enrollment, vTPM provisioning, device-key binding, EFI/NXFS installation and QEMU boot to `[BOOT] Nebulon NKRN entry reached` after 76 seconds. QEMU and swtpm shut down and diagnostics were uploaded.

The same run positively verified the normal artifacts and required rejection of modified signatures for BOOTX64 Authenticode, NBT, NCFG, NBM and NKRN. It also modified the encrypted NBM authentication trailer and confirmed AES-256-GCM decryption failed. These are offline/packaging negative tests; they do not yet prove every corrupted-ESP recovery path.

Still open:

- A QEMU boot with Secure Boot disabled and explicit proof that Stage-1 refuses to proceed.
- PCR 7 mismatch, TPM NV corruption/missing-index and interrupted-provisioning negative boot tests.
- A QEMU run with corrupted NBT/NCFG or damaged recovery NBM proving standalone recovery behavior end to end.
- Persistent UEFI Boot####/BootOrder installation and repair that preserves unrelated entries.
- Authenticated mutable NCFG recovery state.
- Production firmware Secure Boot key enrollment, revocation and signing-key rotation.
- Per-installation encryption-key lifecycle and lost-TPM recovery.
- Physical TPM 2.0 validation (postponed by project scope).

A successful QEMU/vTPM run is integration evidence, not production certification.

## 11. Firmware clock and signed-artifact lifetime

Both EFI stages require UEFI `SecureBoot=1` and `SetupMode=0`; missing, malformed or unsafe firmware variables fail closed. The transferer and Stage-2 obtain UEFI RTC time through Runtime Services and initialize the boot verifier before checking signed artifacts. The verifier requires a nonzero signed timestamp, an expiration later than the signing timestamp, rejects expired signatures, and permits at most five minutes of future timestamp skew. The normal and recovery NBM entry points also initialize this time policy before payload verification, using the NBM EFI ABI wrapper.

The firmware RTC is a wall-clock input and is not a trusted monotonic clock. It can be changed by an attacker with firmware access. TPM NV security-version counters remain the independent anti-rollback mechanism; signature expiry is an additional lifecycle check, not a replacement for TPM anti-rollback or a revocation service.
