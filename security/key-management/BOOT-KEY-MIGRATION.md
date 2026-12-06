# Boot key migration and rotation plan

## Status — 2026-12-06

This document tracks the actual `main` implementation. It distinguishes development/CI success from production readiness.

### Implemented on main

- Stage-2 has a dedicated Ed25519 trust anchor and signing identity, separate from NBM. The CI anchor-consistency check verifies both identities.
- Firmware `BOOTX64.EFI` is Authenticode-signed in the OVMF test path; the Nebulon Stage-2 image is also Nebulon-signed and encrypted before packaging.
- NBEN v2 authenticates the complete fixed 64-byte header as AES-256-GCM additional authenticated data (AAD).
- TPM anti-rollback uses separate NV counter indices for Stage-2, NBM, NBT, NCFG and NBA.
- The current QEMU/swtpm workflow run #224 passed its listed build, signature, encryption/tamper, boot, recovery and 25 GiB image steps. It ran on commit `329433f7f75e9d6869e990890e7bc45d9e16abeb`; current `main` subsequently advanced to `292108314caca40cbd770fb67ce5161ad7095adb`. A successful run against that exact tip is still required.

### Still incomplete

- NBKM v1 remains a shared development encryption-key input. The provisioning script copies the same master key and salt into each target TPM NV index. PCR 7 policy protects access, but this is **not device-unique encryption**.
- A first device-identity provisioning utility now exists at `security/key-management/encryption/nbm/provision-device-wrapping-key.sh`. It creates a TPM-resident RSA-3072 decrypt key, persists it at configurable TPM handles, and exports only the public key plus a public device-key ID. CI now provisions two independent swtpm instances and checks that their public identities differ.
- This is only the device-key generation/export milestone. The key is not yet PCR-policy restricted, no NBDE package envelope or RSA-OAEP wrapping packager exists yet, and the bootloader cannot unwrap this key. Do not use the generated identity to claim device-bound payload encryption.
- The device-specific public-key envelope and TPM private-key unwrap protocol are not implemented. Do not reinterpret the existing 64-byte TPM NV payload or silently change the NBEN v2 layout.
- The mutable `Boot.fail` value is stored in the mutable NCFG region. Its signature exclusion allows legitimate updates, but the value is not independently authenticated or replay-protected by TPM state. A hostile party with disk-write access can tamper with or replay it. TPM-backed recovery state remains required.
- The dedicated Stage-2 development key and other development signing keys remain in the private development repository. They are not production credentials and must not be used for a production release.
- Production key rotation/revocation and physical TPM 2.0 validation remain incomplete.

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

1. **Prototype implemented:** during installation, `provision-device-wrapping-key.sh` generates a non-exportable RSA-3072 TPM decrypt key. The private part remains in that TPM; only the public PEM and a SHA-256-derived device key ID are exported. CI checks uniqueness across two independent swtpm instances. PCR authorization policy and physical-TPM validation are still pending.
2. **Prototype implemented:** the provisioning utility exports only the TPM public key and a non-secret device/key identifier. The installer/package workflow does not yet consume them.
3. The release packager generates a fresh random 256-bit data-encryption key (DEK) and 256-bit salt for each installation image or device-specific package set.
4. The packager encrypts Stage-2 and NBM payloads with AES-256-GCM/HKDF and wraps the DEK to that device's TPM public key. The wrapped DEK and key identifier are carried in a versioned envelope alongside the encrypted payload.
5. At boot, the transferer/loader asks the TPM to unwrap the DEK using the non-exportable private key. The TPM key must be policy-bound to the approved PCR state. No plaintext fallback is allowed.
6. Key rotation provisions a new TPM object and new envelope first. Old keys remain accepted only during an explicitly bounded transition window; removal occurs only after cold-boot, recovery, tamper and rollback tests pass.

The current firmware reads a fixed 64-byte key+salt payload from NV index `0x01800001`. This format cannot by itself implement the above envelope design. The TPM command interface, NBEN envelope, packager and runtime loader must be changed together and versioned. Do not silently reinterpret the existing NV payload.

## Safe migration order

1. **Completed in development:** dedicated Stage-2 public trust anchor and signing path are present and separate from NBM. Production custody and rotation are still pending.
2. **In progress:** device wrapping identity generation and independent-vTPM uniqueness test are implemented. Next add the versioned device-key envelope and host packager that wraps a fresh DEK using RSA-OAEP-SHA-256. Then implement TPM private-key unwrap and bootloader integration. Keep NBKM v1 isolated as a development/test compatibility path; never make it a production fallback.
3. Add vTPM negative tests: wrong TPM identity, missing wrapping object, PCR 7 mismatch, malformed envelope, altered metadata, invalid GCM tag, wrong artifact type, rollback, provisioning interruption and recovery boot.
4. Run clean builds, format tests, QEMU/OVMF Secure Boot, swtpm integration, recovery cold reboot and 25 GiB image packaging against the exact current `main` commit.
5. Validate provisioning and recovery on a physical TPM with Secure Boot enabled. Record TPM vendor/firmware and PCR profile.
6. Only after all preceding checks pass, revoke the old shared NBKM key and old development signing keys, re-sign/re-encrypt release artifacts, and remove obsolete public anchors. Do not assume deleting a file removes historical copies from Git history.

## Production custody

Production key storage, operator controls, rotation, revocation, and offline-device limitations are specified in [PRODUCTION-KEY-OPERATIONS.md](PRODUCTION-KEY-OPERATIONS.md). Production private keys must never be committed to Git or injected as ordinary build artifacts. The current checked-in development keys must be replaced through a controlled key ceremony before any production release.

## Explicit non-goals

- This migration does not alter kernel or driver source.
- GitHub repository privacy, host hardening and CI credential management are outside this OS-side migration.
- A successful swtpm run is not a substitute for physical TPM validation.
