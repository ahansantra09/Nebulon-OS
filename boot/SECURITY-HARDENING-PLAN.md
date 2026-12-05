# Nebulon Boot Security and Hardening Plan

Status: architecture baseline and gap assessment
Scope: `boot/` only. Kernel and driver source trees are explicitly out of scope.
Branch policy: changes land directly on `main`; do not create feature branches.
Compatibility rule: no source or directory moves until the current boot tests and path dependencies are inventoried and a move plan exists.

## 1. Security objective

The intended boot trust policy is:

- `EFI/BOOT/BOOTX64.EFI` is the sole Nebulon executable intentionally left unsigned.
- The transferer is only a valid trust root when the platform firmware authenticates it with UEFI Secure Boot. If Secure Boot is disabled or the Nebulon signing certificate is not enrolled in firmware db, the chain has no authenticated firmware root.
- Every subsequent executable and security-sensitive boot object is authenticated before parsing, mapping, or execution.
- `nebuloader.efi` and every `.nbm` are encrypted at rest with authenticated encryption and are signature-verified after decryption, before UEFI loads or maps executable content.
- Encryption is confidentiality, not authenticity. AES-GCM authentication and a separate publisher signature are both required.
- Boot policy must fail closed on missing signatures, unknown keys, malformed encryption headers, authentication failures, revoked keys, and rollback versions.
- TPM-backed key release and measured boot must be bound to a documented PCR policy. A software vTPM is a development/test implementation, not a substitute for a physical TPM.

This project is aiming at strong, reviewable security engineering. It must not claim government certification or a government-grade assurance level until a threat model, independent review, cryptographic implementation audit, penetration testing, and applicable certification are complete.

## 2. Current repository facts (main branch audit)

### Existing mechanisms

- The transferer is built from `boot/nebuloader/core/transferer.c` into `boot/nebuloader/build/BOOTX64.EFI`.
- The transferer reads the Stage-2 payload, validates its NBEN header, decrypts it with AES-256-GCM, verifies the detached Ed25519 signature using the NBM trust anchor, and only then calls UEFI `LoadImage`.
- The Stage-2 packer is `boot/nebuloader/tools/efi_pack.c`. It signs the raw PE/COFF image and encrypts the signed bytes.
- Boot-time crypto is currently shared from `security/crypto/verification/` and `security/crypto/encryption/`, built as `libnbmcrypto.a`.
- Nebuloader verifies NBT, NCFG, NBA, and NBM signatures with format-specific embedded public keys.
- NCFG and NBA are currently sign-only formats. NCFG's mutable boot-failure field is intentionally outside the signed region; this needs a separate replay/rollback review.
- NBM host tools include `nbm-encrypt` and `nbm-decrypt`.

### Security gaps confirmed by source inspection

1. The transferer source is unsigned by design. Its comment correctly says firmware Secure Boot must authenticate it, but the repository does not currently provision/enroll Nebulon's Secure Boot keys. Secure Boot disabled means no authenticated first stage.
2. The NBM build target `sign-modules` signs and verifies `Nebulon_OS.nbm` and `Recovery.nbm`, but does not encrypt them.
3. The NBM loader accepts both NBEN-wrapped and plain NBM files. It decrypts only when the NBEN magic is present. This violates a strict encrypted-only policy.
4. The current NBM decryption path uses a compile-time embedded master key. Anyone able to extract the boot binary can recover it; encryption with this key does not provide robust confidentiality against an offline attacker.
5. The current Stage-2 packer and transferer use the same NBM signing trust anchor. A dedicated Stage-2 key identity and rotation policy should be considered before production.
6. TPM key release uses TPM NV index `0x01800001` with a SHA-256 PCR 7 `POLICYREAD` session. Provisioning is performed on the target machine with `security/key-management/encryption/nbm/provision-tpm-key.sh`; there is no embedded-key fallback. PCR 7 mismatch, missing TPM, missing NV index, or TPM command failure blocks boot. Firmware/db changes require intentional re-provisioning. TPM provisioning is device-specific; a CI disk image must be provisioned against its own TPM before it can boot.
7. The boot QEMU workflow currently creates a temporary 256 MiB `nebulon-system.img`; it does not produce the requested 25 GB release/test image artifact.
8. The boot workflow stages the two NBM files as ordinary `.nbm` files. Because encryption is not mandatory at the loader boundary, the successful QEMU boot does not prove encrypted-NBM boot.
9. The NBM kernel-loading source must be reviewed for kernel image authentication. This plan does not modify the kernel source tree; any boot-side verification changes must remain under `boot/`.

## 3. Required trust chain

Target chain:

1. UEFI firmware verifies the unsigned-by-Nebulon `BOOTX64.EFI` using enrolled Secure Boot policy.
2. Transferer obtains the Stage-2 decryption key from TPM-sealed provisioning, validates the encrypted container, decrypts, validates the Stage-2 publisher signature, enforces security version/rollback policy, then loads it.
3. Nebuloader validates the NBT signature and its format/version/policy bounds before trusting any path or entry.
4. Nebuloader validates the selected NCFG signature and policy. Mutable fields are narrowly defined, integrity-protected, and cannot modify trust decisions.
5. Nebuloader validates the NBA signature before rendering it. Animation failure must not weaken boot authentication.
6. Nebuloader opens the selected NBM container, requires NBEN (no plaintext fallback), validates header bounds and file type, obtains the correct TPM-authorized key, decrypts/authenticates AES-GCM, verifies the NBM publisher signature, checks security version, and only then maps/executes it.
7. NBM verifies the kernel and any boot executable payload before execution. This must be implemented only in boot-side code for this workstream; kernel/driver source trees remain untouched.
8. Each stage extends a documented measurement into TPM PCRs before transferring control. The event log must be replayable and agree with PCR values.
9. Every verification failure is fail-closed, logged with a stable public error code, and routed to a controlled recovery path that itself is authenticated.

## 4. vTPM and TPM design boundary

- Use TPM 2.0 interfaces and commands, not a home-grown cryptographic substitute.
- In QEMU, use OVMF with a software TPM backend (for example, swtpm) to exercise TPM2 protocol discovery, PCR extension, quote/event-log consistency, and sealed-key policy.
- In production hardware, the same boot policy should use a physical TPM 2.0. A vTPM's isolation and persistence depend on the hypervisor and host; it does not protect against a malicious host.
- Do not embed the production decryption master key in `neb_enc_key.h`, the transferer, Nebuloader, or any public binary. The boot code should request an authorized TPM-unsealed key. Define recovery and re-provisioning before enforcing sealing.
- Define PCR allocation, measured event formats, key hierarchy, sealing policy, PCR reset behavior, firmware update behavior, recovery behavior, and anti-rollback NV counters before enabling mandatory TPM enforcement.

## 5. Folder-structure policy

Do not immediately move existing directories. The current Makefiles use many absolute repository-root paths and shared crypto objects. A bulk move can silently break build dependencies, signing, packaging, or tests.

First create a stable conceptual separation, then migrate one subsystem at a time with compatibility Makefile targets:

- `boot/firmware/`: transferer source, UEFI entry assets, firmware trust policy.
- `boot/loader/`: Nebuloader source and UEFI wrappers.
- `boot/formats/nbt/`, `boot/formats/ncfg/`, `boot/formats/nba/`, `boot/formats/nbm/`: format parsers, validators, format tools and tests.
- `boot/crypto/`: shared freestanding cryptographic primitives and host wrappers, separated by target environment.
- `boot/security/`: trust anchors, signature policy, revocation, key identifiers, security-version policy, TPM interfaces and measured-boot policy.
- `security/key-management/`: development-only provisioning tools and non-production test keys. Production private keys must not be stored in Git.
- `boot/packaging/`: deterministic ESP/NXFS/GPT image assembly and manifest generation.
- `boot/tests/`: unit, malformed-input, tamper, rollback, TPM, integration and QEMU tests.
- Generated outputs stay under each module's `build/` or a single ignored `out/` tree. Never commit generated disk images or private keys as ordinary source assets.

The first implementation pass should add documentation and build/test gates without moving source files. Any later move must preserve old Makefile entry points until all CI jobs prove compatibility.

## 6. 25 GB system disk image target

The release/test image should be a sparse 25 GiB raw GPT disk image created in CI and retained as a workflow artifact.

Proposed partition plan (exact partition sizes to be finalized in the image-builder implementation):

- EFI System Partition: 512 MiB FAT32.
- NXFS system partition: remaining usable space, with a stable installation/partition GUID.
- GPT primary and backup headers validated after assembly.
- EFI contents: transferer, encrypted and signed Stage-2, signed NBT, signed NCFG, signed NBA assets, encrypted and signed normal/recovery NBM containers, boot policy metadata and append-only boot measurement/event log.
- NXFS contents: the kernel payload and later boot-time assets. This workstream does not modify kernel or driver source directories.

The image must be tested in QEMU with OVMF and swtpm. CI must verify partition geometry, filesystem formatting, all signatures, encryption/authentication, expected file placement, TPM measurements, and the serial boot milestones. A successful build alone is not a successful boot test.

## 7. Implementation sequence and acceptance gates

### Phase A — baseline and documentation
- Freeze current working boot-chain baseline.
- Document source layout, build dependencies, artifact formats, trust anchors and current gaps.
- No source moves; no kernel or driver source edits.

### Phase B — strict signed/encrypted artifact pipeline
- Add deterministic signing then encryption for both normal and recovery NBM files.
- Require encrypted NBM containers at runtime; remove plaintext fallback.
- Enforce file type, version, reserved fields, size limits, and exact plaintext/ciphertext size relationships before allocation.
- Verify AES-GCM authentication, then publisher signature, then security version, then map/execute.
- Add negative tests for plaintext, wrong file type, modified header, bad tag, bad signature, truncated input, oversized lengths and revoked/old versions.
- Stage the encrypted outputs, not the plaintext build products.

### Phase C — firmware trust and measured boot
- Specify firmware Secure Boot enrollment and db/dbx update lifecycle.
- Add TPM2 protocol discovery and measured boot event extension.
- Test with OVMF+swtpm; validate event-log replay against PCRs.
- Do not make TPM mandatory until recovery and provisioning are tested.

### Phase D — TPM-sealed encryption keys
- [x] Replace embedded master-key use with TPM NV key release under a documented SHA-256 PCR 7 policy.
- [x] Provision the master key and matching HKDF salt as one 64-byte TPM NV payload; validate NBKM metadata and key ID before provisioning.
- [x] Add target-machine provisioning and explicit `--replace` re-key behavior; no embedded or plaintext fallback exists.
- [ ] Complete positive/negative QEMU TPM tests, PCR mismatch tests, and a signed recovery-key ceremony before production use.

### Phase E — 25 GiB disk image and regression
- [x] Add sparse 25 GiB GPT raw image assembly and artifact packaging to CI.
- [x] Add ESP/NXFS geometry and disk-image validation to CI.
- [ ] Obtain a green full boot run after the TPM key/salt handoff change.
- [ ] Verify normal and recovery paths, PCR readback, signature checks and negative cases under QEMU+OVMF+swtpm.
- [ ] Upload a bootable image and test logs with checksums and a manifest only from a green run.

### Phase F — safe structural cleanup
- Move one source subsystem at a time into the target conceptual layout.
- Preserve Makefile compatibility wrappers during migration.
- Run all unit, signing, encryption, TPM and QEMU tests after each move.
- Remove compatibility paths only after all consumers are migrated.

## 8. Out of scope

- Kernel source implementation or kernel architecture changes.
- Driver source implementation or driver architecture changes.
- Host operating-system protection, host TPM protection, hypervisor hardening, and host-side anti-tamper controls.
- Production certification claims.

## 9. Definition of done

The boot workstream is complete only when:
- The only intentionally unsigned Nebulon EFI executable is the transferer, and firmware Secure Boot authentication is tested and documented.
- Every later executable and boot-critical object is signed and verified before use.
- Stage-2 and all NBM files are encrypted at rest and authenticated before execution.
- Production key material is not embedded in binaries or stored in Git.
- TPM2 measured boot and TPM-sealed key release pass both positive and negative tests using QEMU+swtpm and are designed for physical TPM2.
- Rollback, revocation, recovery, malformed input and tampering tests pass.
- A reproducible 25 GiB GPT+FAT32+NXFS image is generated, boot-tested, checksummed and retained as a CI artifact.
- No kernel or driver source tree was modified in this boot-only workstream.
