# Nebulon OS Boot Engineering Guidelines

**Current implementation snapshot:** 2026-12-06  
This guide is aligned with the current Makefiles and `.github/workflows/boot-qemu.yml`.

## 1. Architecture

```text
UEFI Secure Boot
  -> BOOTX64.EFI (firmware Authenticode trust)
  -> NBEN-encrypted nebuloader.efi
  -> signed NBT
  -> signed NCFG / signed NBA
  -> NBEN-encrypted normal or recovery NBM
  -> signed NKRN and NBDRV payloads
  -> kernel handoff
```

The transferer has no Nebulon detached Ed25519 signature, but it must be Authenticode-signed by a certificate trusted by firmware. Stage-2 and NBM require both encryption/authentication and Nebulon publisher signature verification. NBT, NCFG and NBA are signed but not encrypted.

## 2. Source ownership

- `boot/nebuloader/`: UEFI transferer, Stage-2 orchestration, TPM interface, UEFI wrappers and EFI packer.
- `boot/nbt/`, `boot/ncfg/`, `boot/nbm/`, `boot/nba/`: format libraries, parsers, tools and tests.
- `security/crypto/`: shared freestanding Ed25519/SHA and AES-GCM/HKDF implementation.
- `security/key-management/`: format key-generation and TPM provisioning utilities.
- `boot/build/` and subsystem `build/` folders: generated build/staging outputs, not source ownership.

Do not move source directories until every Makefile, include path, CI path and deploy consumer has been inventoried and validated.

## 3. Build order

Run from repository root:

```sh
make -C boot/nbm clean all
make -C boot/nbt clean all
make -C boot/ncfg clean all
make -C boot/nba clean all
make -C boot/nebuloader clean all
```

NBM builds the shared `libnbmcrypto.a` archive from `security/crypto/`. The format subsystems and Nebuloader link that archive.

## 4. Unit and tool tests

```sh
make -C boot/nbm test
make -C boot/nbt test
make -C boot/ncfg test
make -C boot/nba test
```

These test the libraries and their host-side tools. They do not alone prove UEFI boot success.

## 5. Secure artifact packaging

### NBM

The NBM Makefile's `sign-modules` target signs and verifies the normal and recovery plaintext NBM build outputs. It does **not** encrypt them.

The CI packaging path then encrypts each signed image:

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

The resulting ESP files must be NBEN containers. Never copy the plaintext build outputs to the ESP.

### Stage-2

Build the packer:

```sh
make -C boot/nebuloader efi-pack
```

Packer usage:

```sh
boot/nebuloader/build/bin/efi-pack \
  <authenticode-signed-nebuloader.efi> \
  <output-NBEN-container> \
  <nebuloader-ed25519-private-key.pem> \
  <NBKM-encryption-key-file>
```

The packer appends the Nebulon Ed25519 signature and wraps the signed PE image in an NBEN AES-256-GCM container. The transferer decrypts, verifies the Nebulon signature and passes the recovered PE to UEFI `LoadImage`.

## 6. Deployment warning

The current local convenience targets are **not secure deployment targets**:

- `make -C boot/nebuloader deploy` copies raw `nebuloader.efi`.
- `make -C boot/nbm deploy` copies signed but plaintext `.nbm` files.

The runtime rejects these files because Stage-2 and NBM must be NBEN-encrypted. Use the CI workflow's secure staging process as the reference until those Makefile targets are corrected. Do not infer that a target named `deploy` is secure simply because it runs `scan-keys` or `sign-modules`.

## 7. Complete integration test

The authoritative integration workflow is:

```text
.github/workflows/boot-qemu.yml
```

It builds the components, runs all four format test suites, signs and encrypts artifacts, prepares OVMF Secure Boot variables and swtpm, provisions the TPM NV key under PCR 7, assembles a 25 GiB GPT disk, boots QEMU to kernel handoff, validates measurements, tests recovery and uploads the image and diagnostics.

The CI vTPM is for protocol and integration testing. Physical TPM 2.0 and production Secure Boot enrollment remain separate acceptance gates.

## 8. Security rules

1. Never add a plaintext fallback for Stage-2 or NBM.
2. Verify structure and bounds before trusting lengths or allocating memory.
3. Authenticate AES-GCM before consuming plaintext.
4. Verify the publisher signature before mapping or executing payloads.
5. Enforce the security version before use.
6. Measure only verified images; fail according to the mandatory measurement policy.
7. Recovery must use the same signature, encryption and TPM policy as normal boot.
8. Public keys may be embedded; encryption master keys and signing private keys must not be embedded in boot binaries.
9. Keep the boot chain fail-closed on missing keys, malformed containers, invalid signatures, wrong file types and rollback.
10. Never claim production-grade assurance based only on a unit test or one QEMU boot.

## 9. Known engineering debt

- Local deploy targets do not package encrypted outputs.
- Nebuloader compilation rules need complete compiler-generated header dependencies.
- Stage-2 currently reuses the NBM Ed25519 signing key.
- The current encryption master-key input is shared across installations rather than unique per device.
- NCFG mutable recovery state is not cryptographically authenticated.
- TPM rollback is currently one shared counter for all signed artifact types.

See `SECURITY-HARDENING-PLAN.md` for the acceptance gates.
