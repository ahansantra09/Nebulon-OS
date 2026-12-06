# Boot key migration and rotation plan

## Status

This document defines the safe migration sequence for Nebulon's current boot encryption and signing identities.

- The legacy one-time rotation workflow was removed because it referenced obsolete source paths and generated an embedded AES master-key header. It must not be reintroduced.
- The current NBKM v1 file is a shared development encryption key input. The current TPM provisioning script copies that same master key and salt into each target TPM NV index. This is PCR-policy protected, but it is not per-installation unique.
- Stage-2 currently uses the NBM Ed25519 trust anchor. A dedicated Stage-2 signing identity and verifier anchor are still required.
- Existing keys have **not** been retired. No replacement production key set has been provisioned or tested on physical hardware.
- Existing QEMU/swtpm CI success validates the current integration path only; it does not prove device-unique keying or physical TPM behavior.

## Required trust domains

| Trust domain | Artifact | Required identity |
|---|---|---|
| Firmware | `BOOTX64.EFI` | UEFI Secure Boot Authenticode certificate; no Nebulon Ed25519 signature |
| Stage-2 | `nebuloader.efi` | Dedicated Nebulon Stage-2 Ed25519 key |
| NBM | `.nbm` | NBM Ed25519 key |
| NBT | `.nbt` | NBT Ed25519 key |
| NCFG | `.ncfg` | NCFG Ed25519 key |
| NBA | `.nba` | NBA Ed25519 key |

A verifier must select exactly one trust anchor for the artifact type being checked. Stage-2 must not be verified using the NBM anchor.

## Device-unique encryption design

Do not replace the shared NBKM key with another shared secret, and do not compile an AES key into any boot binary.

1. During installation, the target TPM generates a non-exportable device wrapping key (RSA-3072 with OAEP-SHA-256, or an equivalently supported TPM 2.0 asymmetric decrypt key). The private part remains in that TPM.
2. The installer exports only the TPM public key and a non-secret device/key identifier.
3. The release packager generates a fresh random 256-bit data-encryption key (DEK) and 256-bit salt for each installation image or device-specific package set.
4. The packager encrypts Stage-2 and NBM payloads with AES-256-GCM/HKDF and wraps the DEK to that device's TPM public key. The wrapped DEK and key identifier are carried in a versioned envelope alongside the encrypted payload.
5. At boot, the transferer/loader asks the TPM to unwrap the DEK using the non-exportable private key. The TPM key must be policy-bound to the approved PCR state. No plaintext fallback is allowed.
6. Key rotation provisions a new TPM object and new envelope first. Old keys remain accepted only during an explicitly bounded transition window; removal occurs only after cold-boot, recovery, tamper and rollback tests pass.

The current firmware reads a fixed 64-byte key+salt payload from NV index `0x01800001`. This format cannot by itself implement the above envelope design. The TPM command interface, NBEN header/envelope, packager and runtime loader must be changed together and versioned. Do not silently reinterpret the existing NV payload.

## Safe migration order

1. Add a dedicated Stage-2 public trust anchor and key-generation/signing path. Keep the existing Stage-2/NBM anchor accepted only for an explicitly versioned compatibility window.
2. Add the versioned device-key envelope and TPM unwrap path. Keep NBKM v1 parsing isolated as a development/test compatibility path; never make it a fallback in production.
3. Add vTPM negative tests: wrong TPM identity, missing wrapping object, PCR 7 mismatch, malformed envelope, altered metadata, invalid GCM tag, wrong artifact type, rollback, provisioning interruption and recovery boot.
4. Run clean builds, format tests, QEMU/OVMF Secure Boot, swtpm integration, recovery cold reboot and 25 GiB image packaging.
5. Validate provisioning and recovery on a physical TPM with Secure Boot enabled. Record TPM vendor/firmware and PCR profile.
6. Only after all preceding checks pass, revoke the old shared NBKM key and old signing keys, re-sign/re-encrypt release artifacts, and remove obsolete public anchors. Do not assume deleting a file removes historical copies from Git history.

## Production custody

Production key storage, operator controls, rotation, revocation, and offline-device limitations are specified in [PRODUCTION-KEY-OPERATIONS.md](PRODUCTION-KEY-OPERATIONS.md). That policy is part of this migration: production private keys must never be committed to Git or injected as ordinary build artifacts. The current checked-in development keys must be replaced through a controlled key ceremony before any production release.

## Explicit non-goals

- This migration does not alter kernel or driver source.
- GitHub repository privacy, host hardening and CI credential management are outside this OS-side migration.
- A successful swtpm run is not a substitute for physical TPM validation.
