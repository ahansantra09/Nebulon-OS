# Boot key migration and rotation plan

## Status — 2026-12-06

This document tracks the device-bound boot-encryption implementation on main. A passing swtpm/QEMU run is development acceptance, not physical TPM or production certification.

### Implemented

- Stage-2 has a dedicated Ed25519 trust anchor and signing identity, separate from NBM.
- NBEN v2 authenticates its fixed header as AES-256-GCM additional authenticated data.
- NBDE v1 wraps each artifact's complete NBKM v1 key file using RSA-3072 OAEP-SHA256.
- Artifact type 1 covers NBM; artifact type 2 covers the Stage-2 EFI image.
- Each artifact gets a fresh NBKM key and salt. Stage-2, normal NBM and recovery NBM do not share a DEK.
- Device wrapping keys are generated inside the TPM and are non-exportable. Only the public key and 16-byte device ID are exported.
- The TPM wrapping object and device-ID NV index 0x01800007 are protected by a SHA-256 PCR 7 policy.
- Nebuloader's transferer validates NBDE type 2 and uses the TPM to unwrap the Stage-2 key. The NBM loader validates NBDE type 1 and uses the same TPM identity.
- The transferer and NBM loader reject legacy NBEN-only and plaintext artifacts. There is no shared-key fallback in the current boot path.
- Independent vTPM provisioning verifies that two TPMs receive different RSA public identities and device IDs.
- The QEMU workflow packages a 25 GiB sparse boot disk and exercises Stage-2, normal NBM, recovery NBM and kernel handoff using NBDE.

### Latest verified run

Run #263 passed on commit bcaf33f6d5d5ec3232a421a172446a157921e3c8:
- device-unique TPM key provisioning;
- NBDE NBM packaging and OAEP round-trip tests;
- Stage-2 and NBM compilation;
- first-boot fail-closed behavior before device provisioning;
- full QEMU boot through device-bound Stage-2 and NBM;
- recovery boot and 25 GiB image packaging.

Subsequent commits remove the legacy shared-key provisioning path and NBEN compatibility branches. Those changes must pass the workflow on the exact current main tip before this document can claim final acceptance.

### Remaining before production

- Re-run the full workflow after removal of legacy shared-key provisioning and NBEN fallbacks.
- Add explicit negative CI tests for PCR 7 mismatch, missing device-ID NV index, malformed NBDE headers and signature tampering. Wrong-device OAEP rejection and NBEN GCM tampering are already covered by host tests.
- Extend TPM failure accounting into the kernel so failures after ExitBootServices are recorded; the current bootloader only records verified pre-handoff success.
- Complete key rotation/revocation and interrupted-provisioning recovery procedures.
- Validate on physical TPM 2.0 devices with Secure Boot enabled and record TPM vendor, firmware and PCR profile.
- Move production signing private keys to offline/HSM custody. The development keys in this private repository are not production credentials.

## Trust domains

| Trust domain | Artifact | Required identity |
|---|---|---|
| Firmware | BOOTX64.EFI | UEFI Secure Boot Authenticode certificate; no Nebulon Ed25519 signature |
| Stage-2 | nebuloader.efi | Dedicated Stage-2 Ed25519 key |
| NBM | .nbm | NBM Ed25519 key |
| NBT | .nbt | NBT Ed25519 key |
| NCFG | .ncfg | NCFG Ed25519 key |
| NBA | .nba | NBA Ed25519 key |

A verifier must select exactly one trust anchor for the artifact type being checked. Stage-2 must not be verified using the NBM anchor.

## Device-unique encryption design

1. Installation provisions a TPM-resident RSA-3072 decrypt-only key. Its private portion never leaves the TPM.
2. The TPM object authPolicy and the public-key ID NV index are bound to the intended PCR 7 state.
3. The installer exports only the public key and its 16-byte identifier.
4. The packager generates a fresh NBKM key file per artifact, encrypts the artifact using NBEN v2, and wraps the complete NBKM key file using RSA-OAEP-SHA256.
5. The NBDE header identifies the intended device and artifact type. The TPM-protected ID must match before unwrap.
6. The transferer and NBM loader require TPM unwrap, NBEN GCM authentication and artifact signature validation before execution.
7. Rotation creates a new TPM object and re-packages all required artifacts. Old identity removal is allowed only after cold-boot, recovery, wrong-device and rollback tests pass.

The old shared encryption.key file is no longer consumed by the current boot path. It remains in the repository as a development-era artifact pending controlled archival/removal; it must not be used for production packaging.

## Rollback counters

Independent TPM NV counters are provisioned for NBM, Stage-2, NBT, NCFG, NBA, NKRN and NBDRV at indices 0x01800002 through 0x01800006, 0x0180000A and 0x0180000B. BootAttempts and BootSuccesses use 0x01800008 and 0x01800009. The provisioners seed each monotonic counter once and refuse to overwrite existing state; they do not copy a shared NBKM key into TPM NV.

## Mutable recovery state

Implemented for the bootloader handoff path. TPM NV monotonic counters at 0x01800008 (attempts) and 0x01800009 (successes) are authoritative; the recovery count is attempts minus successes. Nebuloader increments attempts before loading the selected NBM. A verified NBM handoff calls the Stage-2 TpmRecordBootSuccess callback before ExitBootServices; the Recovery NBM uses the same callback to catch up pending failures before cold reboot. Recovery is entered after three unacknowledged attempts. NCFG Boot.fail remains a mutable display/cache mirror and cannot independently force or suppress recovery. Replaying or editing the NCFG file cannot roll back TPM counter state.

Remaining limitation: failures after ExitBootServices, including a later kernel crash, are not yet recorded by a kernel TPM driver. That belongs to the postponed kernel/driver stage. Physical TPM validation and negative PCR/replay tests are also still required.

## Production custody

See PRODUCTION-KEY-OPERATIONS.md for offline signing-key custody, operator controls, rotation and revocation. Production private keys must never be committed to Git or injected as ordinary build artifacts. The checked-in development key material must be replaced through a controlled key ceremony before release.

## Explicit non-goals

- Kernel and driver implementation is outside this boot/security stage.
- GitHub host hardening and repository privacy are outside this OS-side migration.
- A successful swtpm run is not a substitute for physical TPM validation.
