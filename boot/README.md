# Nebulon OS Boot Subsystem

**Status snapshot:** 2026-12-06  
**Branch:** `main` only  
**Scope:** UEFI boot chain and boot-side verification. Kernel and driver source implementations are not changed by this workstream.

This README describes the repository as it exists, not only the intended architecture. Where a build/deploy target does not yet satisfy the runtime security policy, that mismatch is called out explicitly.

## 1. Responsibilities

`boot/` owns:

- UEFI transferer and Nebuloader.
- NBT, NCFG, NBM and NBA boot formats and their parsers/tools.
- Boot selection, recovery orchestration and boot logging integration.
- Boot-side signature, encryption, TPM key-release, rollback and measurement sequencing.
- ESP/disk staging and QEMU boot integration.

Shared primitives live in the repository-level `security/crypto/`. Format key generation and TPM provisioning tools live in `security/key-management/`.

Host-side repository protection, GitHub account protection and developer-workstation hardening are not part of the OS security design described here.

## 2. Actual source layout

```text
boot/
├── nebuloader/
│   ├── core/
│   │   ├── transferer.c       Stage-1 UEFI application
│   │   ├── boot.c             Stage-2 boot orchestration
│   │   └── tpm.c              TPM2 key release, rollback and measurement
│   ├── src/
│   │   ├── nbt.c              NBT UEFI file wrapper
│   │   ├── ncfg.c             NCFG UEFI file wrapper
│   │   ├── nbm.c              encrypted NBM loading and verification
│   │   ├── nba.c              signed animation handling
│   │   └── nvtx_wrapper.c     boot log integration
│   ├── include/
│   ├── tools/efi_pack.c       host-side Stage-2 signing/encryption packer
│   └── Makefile
├── nbt/                       NBT format, library, tools and tests
├── ncfg/                      NCFG format, library, tools and tests
├── nbm/                       NBM format, loader, modules, tools and tests
├── nba/                       NBA format, library, tools and tests
├── gnu-efi/                   UEFI headers and link support
├── build/                     ESP staging/mount workspace
├── .nba/                      retained legacy/working animation assets
├── Boot-flow.md
├── SECURITY-HARDENING-PLAN.md
├── guidelines.md
└── spec.md
```

Shared implementation and key-management paths:

```text
security/
├── crypto/
│   ├── verification/           Ed25519, SHA-256/SHA-512, NEB format verifier
│   └── encryption/             AES-256-GCM, HKDF-SHA256, NBEN boot decrypt
└── key-management/
    ├── security/{nbm,nbt,ncfg,nba,nbdrv,nkrn}/
    └── encryption/nbm/
```

The current repository also contains checked-in `build/` outputs. Their presence does not prove freshness; clean builds and the CI run are the authority for current build results. `boot/nba/` is the active NBA implementation. `boot/.nba/` is not the active implementation directory.

## 3. Boot chain and artifact policy

| Artifact | Authentication | Encryption | Current implementation |
|---|---|---|---|
| `BOOTX64.EFI` | UEFI Secure Boot / PE Authenticode | No | Nebulon detached signature intentionally absent; firmware signature is still required |
| `nebuloader.efi` | Nebulon Ed25519 trailer + UEFI PE Authenticode | NBEN / AES-256-GCM | Transferer decrypts, verifies Nebulon signature, then calls `LoadImage` |
| `.nbt` | Ed25519 detached trailer | No | Nebuloader verifies before parsing |
| `.ncfg` | Ed25519 detached trailer over immutable region | No | Nebuloader verifies before parsing; mutable `Boot.fail` is outside signed region |
| `.nba` | Ed25519 detached trailer | No | Nebuloader verifies before decoding |
| `.nbm` | External NEB signature; NBM internal signature is also checked by the NBM loader when declared | NBEN / AES-256-GCM | Plaintext is rejected; TPM key release is required |
| `.nkrn` | Ed25519 detached trailer | Not currently encrypted | NBM boot code verifies, enforces version and measures before handoff |
| `.nbdrv` | Ed25519 detached trailer | Not currently encrypted | NBM boot code verifies, enforces version and measures before handoff |

The transferer is not self-authenticating. It is trusted only when UEFI Secure Boot is enabled and the firmware trusts its Authenticode signer. The CI uses an ephemeral test certificate; production firmware key enrollment is not yet established.

## 4. Build order

From the repository root:

```sh
make -C boot/nbm clean all
make -C boot/nbt clean all
make -C boot/ncfg clean all
make -C boot/nba clean all
make -C boot/nebuloader clean all
```

Why this order:

1. NBM builds the shared `libnbmcrypto.a` from `security/crypto/` and the NBM runtime/tools.
2. NBT, NCFG and NBA consume the shared verifier archive.
3. Nebuloader links NBT, NBM, NBA, NVTX and the shared crypto archive.

Build products are placed under each subsystem's `build/` directory. The EFI output from `make -C boot/nebuloader all` is a raw build output; it is not the encrypted ESP payload.

## 5. Tests

```sh
make -C boot/nbm test
make -C boot/nbt test
make -C boot/ncfg test
make -C boot/nba test
```

The complete UEFI integration workflow is `.github/workflows/boot-qemu.yml`. It currently:

- Cleans and builds the boot components.
- Runs the NBM, NBT, NCFG and NBA master test suites.
- Checks embedded format public keys against the corresponding signing keys.
- Signs normal and recovery NBM images and encrypts both for ESP staging.
- Authenticode-signs the transferer and Stage-2 with a temporary CI certificate.
- Provisions a QEMU software TPM (swtpm) under a PCR 7 policy.
- Builds a 25 GiB GPT image with a 512 MiB FAT32 ESP and an NXFS partition.
- Boots through OVMF Secure Boot and swtpm, checks the kernel handoff and PCR measurements.
- Exercises recovery and a cold reboot.
- Uploads the sparse 25 GiB image and diagnostics as workflow artifacts.

The latest inspected successful run is [run 47513703619](https://github.com/ahansantra09/Nebulon-OS/actions/runs/47513703619), on commit `b10627245ad63b475fda73a8d6548a6e990a7f57`. It uploaded `nebulon-system-25GiB` and `nebulon-nbm-entry-diagnostics`. The current main tip subsequently received the signature-refresh commit `09f391f73befe7dc1c60bfe1bff37a3de271ad62`; that exact tip has not yet been independently rerun in the inspected evidence.

## 6. Important deployment mismatch

The current local convenience deploy targets do **not** implement the encrypted-only runtime contract:

- `make -C boot/nebuloader deploy` copies raw `nebuloader.efi` to the ESP. The transferer expects an NBEN container and rejects this plaintext file.
- `make -C boot/nbm deploy` runs `sign-modules` but copies plaintext `.nbm` files. The current NBM loader rejects plaintext NBMs.

The CI workflow avoids these targets for its secure ESP image: it explicitly runs `efi-pack` for Stage-2 and `nbm-encrypt` for both NBM files. Until the local deploy targets are corrected, use the CI packaging path as the reference implementation and do not treat the convenience deploy targets as a secure deploy path.

## 7. Security status

The current implementation has real AES-256-GCM/HKDF decryption, Ed25519 verification, TPM NV key release under PCR 7, a TPM NV rollback counter, PCR 4 measurement, encrypted-only NBM loading and QEMU recovery coverage.

It is not yet a production security certification. Important remaining items include a separate Stage-2 signing identity, per-device encryption-key derivation/provisioning instead of one shared development master key, a reviewed key rotation/revocation model, authenticated mutable boot state, explicit PCR-mismatch and broader boot-time tamper tests, physical TPM/Secure Boot validation, and repair of the local deploy targets.

See [Boot-flow.md](Boot-flow.md) and [SECURITY-HARDENING-PLAN.md](SECURITY-HARDENING-PLAN.md) for the detailed, source-aligned descriptions.


## 8. Standard build interface

Use the subsystem orchestrator:

```sh
make -C boot all
make -C boot test
make -C boot clean
make -C boot list
```

Active module targets are `all`, `dirs`, `libs`, `tools`, `files`,
`artifacts`, `test`, `sign`, `encrypt` (NBM only), `verify`,
`clean`, `list`, and `help`. Module Makefiles do not expose
`install`, `deploy`, or `rebuild`.

The build publishes one executable per format in the repository root
`tools/`: `nbm`, `nbt`, `ncfg`, `nba`, and `nebuloader`.
Subcommands share that one executable; internal implementation sources
may remain separated. Persistent starting files and their corresponding
format artifacts live directly in each module's `files/` directory; only
intermediate build outputs live under `build/`. Test runners are built under root `tests/`;
transient test data is directed to `/tmp`.

Signing, encryption and verification require exactly one explicit
`INPUT`. Signing and encryption retain the same filename and extension.
Verification prints only `YES` or `NO`. Deployment is handled by
`boot/deploy.sh`, which uses the published tools and delegates disk
deployment to `vm/Makefile`. It requires a prepared EFI staging tree,
existing VM image, NBM signing key and target device wrapping public key.
