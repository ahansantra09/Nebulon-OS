# Nebulon OS Boot Security — Verified Status and Completion Plan

**Snapshot:** 2026-12-18  
**Branch policy:** `main` only; no feature branches.  
**Scope:** OS-side boot security and boot-side payload verification. Kernel/driver source changes and host-side security are excluded.

This document is intentionally evidence-based. “Implemented” means source exists and is connected to the path described; “CI-tested” means the current workflow executes a corresponding test; “production-ready” is a separate and much higher bar.

## 1. Security objective

Nebulon is targeting a Windows-class secure boot and OS protection model:

- Firmware-authenticated first stage.
- Signed and verified boot chain.
- Encrypted/authenticated Nebuloader and every NBM.
- TPM 2.0-backed key release and anti-rollback.
- Measured boot.
- Authenticated kernel and driver payloads.
- Recovery that cannot bypass the trust chain.
- Explicit key identity, rotation, revocation and recovery procedures.

The intended Nebulon signing policy is that `BOOTX64.EFI` is the only EFI executable without a Nebulon detached Ed25519 signature. It is still required to carry a firmware-trusted PE Authenticode signature. It must never be described as an unsigned firmware image.

“Windows-class” is a target, not a certification claim. No government-grade or production assurance claim is justified without independent security review, hardware testing, threat-model validation and applicable certification.

## 2. Verified implementation facts

### 2.1 Transferer and Stage-2

Source: `boot/nebuloader/core/transferer.c`, `boot/nebuloader/tools/efi_pack.c`, `boot/nebuloader/Makefile`.

- Transferer requires NBEN Stage-2 container, EFI file type, valid flags, zero reserved fields and exact size relationships.
- TPM key release is mandatory for Stage-2 decryption.
- AES-256-GCM/HKDF-SHA256 is used.
- The decrypted image is checked with the Nebulon Ed25519 EFI verifier.
- Signed security version is checked against TPM NV counter `0x01800002`.
- The detached trailer is stripped before UEFI `LoadImage`.
- CI generates a separate ephemeral Stage-2 Ed25519 signing identity, injects its public anchor into the boot verifier, signs the raw PE, and encrypts it as EFI type. Production Stage-2 key custody/rotation remains a release gate.
- CI additionally Authenticode-signs the transferer and Stage-2 PE with a temporary test certificate so OVMF Secure Boot accepts them.

**Important identity gap:** Stage-2 currently reuses the NBM Ed25519 signing identity. A dedicated Stage-2 publisher key and key-version/revocation lifecycle are not implemented.

### 2.2 NBM encryption and verification

Source: `boot/nebuloader/src/nbm.c`, `boot/nbm/src/nbm_load.c`, `boot/nbm/src/nbm_signature.c`.

The current loader is encrypted-only. It:

1. Rejects a missing or malformed NBEN header.
2. Requires NBM file type and expected flags.
3. Validates reserved fields and bounded sizes.
4. Reads the TPM-protected master key and HKDF salt.
5. Authenticates/decrypts AES-256-GCM.
6. Verifies the external Ed25519 NEB signature.
7. Enforces the TPM security version.
8. Measures the verified image into PCR 4.
9. Passes the plaintext to the NBM parser/loader.

The NBM library independently checks its internal signature when the NBM header marks the image as signed. **The previous claim that the current loader accepts plaintext NBM files is stale and is withdrawn.**

### 2.3 NBT, NCFG and NBA

- NBT: Ed25519 detached signature verified before parsing.
- NCFG: Ed25519 detached signature verified before parsing; the mutable region is outside the signed region.
- NBA: Ed25519 detached signature verified before frame decoding.
- These formats are signed, not encrypted. This is intentional in the current format policy; they do not contain executable code in the same sense as NBM.
- NCFG `Boot.fail` is deliberately mutable and CRC-refreshed. CRC is not a cryptographic authenticator, so this state can be modified offline. The policy effect is primarily boot selection/availability, but it must be hardened before production.

### 2.4 Kernel and driver payloads

Source: `boot/nbm/Nebulon_OS.c` and the CI workflow.

The NBM kernel loader verifies NKRN and NBDRV detached signatures, checks their security versions and measures them through TPM callbacks before handoff. CI builds and signs the kernel and 24 driver payloads, checks tamper rejection and validates the persistent driver-list handoff.

Kernel and driver source trees remain out of scope for source modification in this workstream.

## 3. TPM and vTPM implementation

Source: `boot/nebuloader/core/tpm.c`, `boot/nebuloader/include/neb_tpm.h`, `security/key-management/encryption/nbm/provision-tpm-key.sh`.

| Object | Current implementation |
|---|---|
| TPM NV `0x01800001` | 64 bytes: 32-byte master key + 32-byte HKDF salt |
| TPM NV `0x01800002` | NBM monotonic security-version counter |
| TPM NV `0x01800003` | Stage-2 monotonic security-version counter |
| TPM NV `0x01800004` | NBT monotonic security-version counter |
| TPM NV `0x01800005` | NCFG monotonic security-version counter |
| TPM NV `0x01800006` | NBA monotonic security-version counter |
| TPM NV `0x0180000A` | NKRN monotonic security-version counter |
| TPM NV `0x0180000B` | NBDRV monotonic security-version counter |
| TPM NV `0x01800008/09` | Boot-attempt / boot-success counters |
| PCR 7 | SHA-256 policy for protected NV access |
| PCR 4 | Firmware and Nebulon verified-image measurement |

The provisioning script validates the 114-byte NBKM v1 container, checks the key ID against SHA-256(master key), captures PCR 7, creates the policy, provisions the key+salt NV index and initializes the rollback counter.

The UEFI TPM implementation creates a policy session, applies PCR 7, reads the key material and clears transient buffers. Missing TPM, missing NV data or a policy failure blocks encrypted boot; no embedded-key/plaintext fallback is present in the transferer or NBM loader.

Anti-rollback now uses independent TPM NV counters for Stage-2, NBM, NBT,
NCFG, NBA, NKRN and NBDRV. Kernel and driver payload callbacks select their own
counter identities. CI must provision and exercise all seven channels on swtpm.

A QEMU swtpm is a vTPM test backend. It proves protocol and state-machine integration in the VM; it does not prove physical TPM isolation or protection from a hostile hypervisor.

## 4. Encryption and key-management assessment

### Implemented

- AES-256-GCM with a 128-bit authentication tag.
- HKDF-SHA256 per-file key derivation using the NBEN key identifier, file type and flags.
- NBEN header validation and strict type checks in the UEFI consumers.
- TPM NV storage for master key and salt.
- Key and salt clearing in the transferer and NBM loader after use.
- Independent format signing anchors for NBM, NBT, NCFG and NBA.

### Remaining OS-side key risks

1. The current NBKM master-key file is a shared development key input to packaging and provisioning. Provisioning the same material into each TPM protects access through that TPM policy, but does not make the underlying master key unique per device.
2. Stage-2 and NBM use distinct ephemeral identities in QEMU CI; production HSM-backed keys and independent rotation/revocation ceremonies remain outstanding.
3. The current key model needs explicit key-version acceptance, revocation semantics and recovery-key ceremony, not only key generation.
4. Independent per-format counters now exist for the seven artifact families; counter recovery/exhaustion tests remain outstanding.
5. The format-signing keys currently represent a development signing set. The OS trust model needs a documented root/intermediate or per-purpose authority hierarchy and a recovery procedure.
6. NBEN format version 2 authenticates the complete fixed 64-byte header as AES-256-GCM additional authenticated data (AAD). Host encryption/decryption and the freestanding UEFI decryptor use the same header bytes. Compile-time assertions enforce a 64-byte host and boot header. CI run #215 passed the full QEMU boot chain after this change. The format revision still needs explicit cross-implementation known-answer tests and canonical serialization review before production.

The public salt in `security/crypto/encryption/include/neb_enc_key.h` is not the master key. The master key is read from TPM NV at boot.

## 5. Build and deployment reality

The subsystem Makefiles build the libraries and tools. The CI workflow is currently the only inspected complete secure packaging path.

**Two local deploy targets are incompatible with encrypted-only boot:**

Those deployment defects were addressed on `main`: the NBM deploy target signs and encrypts normal/recovery modules; the Nebuloader deploy target is fail-closed until a distinct Stage-2 trust anchor is wired into the verifier. CI uses `efi-pack` and `nbm-encrypt` before constructing the ESP.

Nebuloader's object rules also do not currently show compiler-generated dependency-file inclusion comparable to the other subsystem Makefiles; header changes can leave stale objects in incremental builds. A clean CI build mitigates this for CI, but local incremental build correctness still needs work.

## 6. Current CI evidence

Workflow: `.github/workflows/boot-qemu.yml`.

Latest inspected successful run: [47513703619](https://github.com/ahansantra09/Nebulon-OS/actions/runs/47513703619), head commit `b10627245ad63b475fda73a8d6548a6e990a7f57`.

The successful job ran:

- NBM, NBT, NCFG and NBA test suites.
- Embedded signing-anchor/key consistency checks.
- Encrypted NBM round-trip for normal and recovery images.
- GCM tag tampering, wrong file type and truncated-container rejection.
- Temporary OVMF Secure Boot certificate enrollment and Authenticode checks.
- swtpm missing-key fail-closed test, PCR 7-bound provisioning and subsequent boot.
- 25 GiB GPT image assembly with FAT32 ESP and NXFS.
- QEMU boot to kernel handoff, PCR 4 measurement and PCR readback.
- Kernel/driver signature and tamper checks.
- 24-driver handoff verification.
- Recovery NBM cold reboot followed by normal boot and persistent fail-counter reset.
- 25 GiB disk artifact and diagnostics upload.

Artifacts from that run were present at inspection: `nebulon-system-25GiB` and `nebulon-nbm-entry-diagnostics`.

The current main tip subsequently received a signature-refresh commit. The evidence above applies to the successful workflow run's head commit; a fresh run against the exact current main tip is still needed.

## 7. Remaining acceptance work

### A. Trust chain and artifact pipeline

- [ ] Create a dedicated Stage-2 Ed25519 signing identity and embed its public anchor.
- [ ] Keep the transferer Authenticode-signed by the firmware trust store; document production PK/KEK/db enrollment and dbx revocation.
- [x] Correct the NBM local deploy target to encrypt normal and recovery modules before copying them to the ESP (development key only; device-specific envelopes remain pending).
- [x] Correct the Nebuloader local deploy target to require an Authenticode-signed Stage-2 input, a dedicated Stage-2 signing key distinct from the NBM key, and an encryption key; it packages Stage-2 before deployment and refuses unsafe implicit/plaintext deployment.
- [x] Bind the fixed NBEN v2 header as GCM AAD; full QEMU boot passed in CI run [#215](https://github.com/ahansantra09/Nebulon-OS/actions/runs/47609688495).
- [ ] Add a boot-time corrupted-NBM image test that proves rejection before execution.
- [x] Make NBM PCR4 measurement mandatory: missing TCG2 or a failed extension blocks module execution; installed-image QEMU regression passed in run [#288](https://github.com/ahansantra09/Nebulon-OS/actions/runs/50254199042).

### B. TPM, rollback and recovery

- [ ] Add explicit PCR 7 mismatch tests.
- [ ] Add NV index corruption, missing-index, wrong-policy and interrupted-provisioning tests.
- [ ] Define per-component or coordinated release rollback semantics; avoid accidental cross-format version coupling.
- [ ] Authenticate mutable NCFG recovery state or move it to TPM-backed state with replay protection.
- [ ] Define recovery-key rotation and lost-TPM recovery without bypassing signature verification.
- [ ] Validate the same provisioning and boot policy on physical TPM 2.0 hardware.

### C. Key lifecycle

- [ ] Replace the shared development encryption master-key model with per-installation key provisioning/derivation.
- [ ] Separate Stage-2, NBM, NBT, NCFG, NBA, NKRN and NBDRV signing authorities where compromise domains differ.
- [ ] Define key identifiers, key versions, revocation lists, overlap windows and re-sign/re-encrypt migration.
- [ ] Add key-rotation and revoked-key negative tests.

### D. Build and documentation

- [ ] Provide one supported local installer that uses the CI-equivalent Stage-2/NBM packagers, installs the ESP/NXFS payloads, and safely creates/repairs UEFI NVRAM entries. The current NBM script and Nebuloader host commands are packaging primitives, not a complete installer.
- [x] Add compiler-generated header dependency files to Nebuloader UEFI/wrapper objects.
- [ ] Keep source tree, build graph, artifact layout and documentation in agreement.
- [ ] Re-run the complete workflow on the current main tip after documentation and subsequent code changes.

## 8. Explicit exclusions

- GitHub private-repository protection, Actions secrets, repository permissions and developer-host hardening.
- Host OS, host TPM, hypervisor security and host-side anti-tamper.
- Kernel and driver source implementation changes.
- Claims of Windows certification, Common Criteria certification or government-grade certification.

## 9. Definition of done

Boot security is complete only when the full firmware-to-kernel chain is authenticated, Stage-2 and every NBM are encrypted and authenticated, the correct TPM-authorized key is required, rollback/revocation/recovery behavior is tested, mutable boot state cannot be abused to bypass trust, and a reproducible 10 GiB image passes positive and negative QEMU+swtpm tests plus physical TPM/Secure Boot validation.

A successful build or a successful normal boot alone is not sufficient.


## 10. Deployment/build fixes committed on main

The local NBM deployment target now runs the existing NBM encryptor for both normal and recovery modules and copies only the encrypted outputs to the EFI System Partition. It uses the checked-in development encryption key only; this is not per-device provisioning and is not production-safe.

The Nebuloader deployment target no longer copies the raw Stage-2 PE. It requires an Authenticode-signed Stage-2 input, a dedicated Stage-2 Ed25519 key, and an encryption key, then invokes `efi-pack` before copying the NBEN container. It explicitly rejects reuse of the NBM signing-key path. Until the dedicated Stage-2 key and its boot-time public trust anchor are implemented, this target intentionally refuses deployment rather than silently reusing the NBM identity.

Nebuloader compilation now emits and includes GCC dependency files for UEFI and wrapper objects, so header changes trigger the appropriate rebuilds.


### Deployment target safety note

The NBM local deploy target now signs then encrypts both normal and recovery modules before installing them. It uses the existing shared development encryption key and therefore is not the final per-device release flow.

The Nebuloader local deploy target is deliberately fail-closed. Although the host `efi-pack` tool can create an encrypted Stage-2 container, the current boot verifier still selects the NBM trust anchor for EFI Stage-2. Merely signing with a new Stage-2 key would therefore produce a package that the current transferer rejects. Deployment remains disabled until a distinct Stage-2 trust anchor and verifier path are added and tested.

Nebuloader UEFI/wrapper compilation now emits and includes GCC dependency files, preventing stale objects after header changes.

## 6.2 Current installed-image QEMU evidence (2026-12-18)

Run [#288](https://github.com/ahansantra09/Nebulon-OS/actions/runs/50254199042), commit `a445edea`, passed on `main`. It ran shared cryptography assurance tests, built and verified the sparse 10 GiB GPT disk, enrolled OVMF Secure Boot test keys, provisioned and reused the same swtpm identity, installed the staged ESP/NXFS payloads, and reached `[BOOT] Nebulon NKRN entry reached` after 76 seconds.

The run's negative tests confirmed rejection of altered BOOTX64 Authenticode, NBT, NCFG, NBM and NKRN signature trailers, plus AES-256-GCM rejection of a modified encrypted NBM. The QEMU/vTPM processes shut down and diagnostics uploaded successfully.

This does not close the boot-time damaged-ESP/recovery tests, Secure Boot-disabled boot test, PCR7/TPM-NV corruption tests, persistent NVRAM installer, production key lifecycle or physical TPM validation. The latter remains postponed by project scope.

## 6.1 Current QEMU verification update (2026-12-18)

The latest successful installed-image run before adding the new NKRN negative-test step is run [50251623130](https://github.com/ahansantra09/Nebulon-OS/actions/runs/50251623130), commit `bbbd190`. It completed clean packaging, 10 GiB GPT image verification, OVMF Secure Boot enrollment, vTPM provisioning, boot-time Secure Boot/SetupMode and firmware-time policy initialization, TPM-protected NVTX integrity-key acceptance, NVTX log creation, and QEMU boot to `[BOOT] Nebulon NKRN entry reached` after 64 seconds. The workflow shut down QEMU/vTPM and uploaded diagnostics.

A follow-up change adds a negative test that flips a byte in the signed NKRN signature trailer and requires the format-specific verifier to reject it. That follow-up must pass before this negative test is marked CI-tested. The successful run does not prove physical TPM/Secure Boot behavior, production key lifecycle, or every corruption/recovery path.

