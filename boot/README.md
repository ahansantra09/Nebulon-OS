# Boot Subsystem

This directory contains the UEFI boot chain, boot formats, boot-specific policy/orchestration, build rules and boot specifications. Shared cryptographic implementations are owned by the repository-level `security/` subsystem.

## Current source layout

```text
boot/
├── nebuloader/       UEFI transferer + Stage-2 manager, wrappers, EFI packer
├── nbt/              Nebulon Boot Table format, parser, tools and tests
├── ncfg/             Nebulon Configuration format, parser, tools and tests
├── nbm/              Nebulon Boot Module runtime, loader library, crypto,
│                     signing/encryption tools and normal/recovery modules
├── nba/              Nebulon Boot Animation format, encoder, verifier and assets
├── key-management/   Boot artifact key-generation/provisioning integration
├── gnu-efi/          UEFI headers, libraries and build support
├── build/            EFI staging/mount workspace (generated)
├── .nba/             Legacy/working animation assets; audit before migration
├── Boot-flow.md      Existing boot-flow description
├── guidelines.md    Boot engineering guidelines
├── spec.md           Boot subsystem specification
└── VERSION           Boot subsystem version
```

Shared cryptographic source has been moved to `../security/crypto/`. Boot-specific signing, encryption orchestration and key provisioning remain connected through the existing boot Makefiles. Key material is not part of the shared source subsystem.

## Shared security subsystem

The shared security source tree is at the repository root: `security/crypto/verification/` and `security/crypto/encryption/`. Boot consumers link the shared implementations; boot components own only boot-specific trust decisions and sequencing. See `../security/README.md`.

## TPM key provisioning

Boot decryption keys are not embedded in the transferer, Nebuloader or crypto library. Before first boot, provision the target TPM from an already booted Linux installation with UEFI Secure Boot enabled:

\`\`\`sh
sudo boot/key-management/encryption/nbm/provision-tpm-key.sh \
  boot/key-management/encryption/nbm/keys/encryption.key
\`\`\`

The script stores the 32-byte key in TPM NV index \`0x01800001\`, protected by a SHA-256 PCR 7 policy. The next boot must have the same firmware/Secure Boot measurements. Firmware updates or Secure Boot key/db changes require controlled re-provisioning with \`--replace\`. If TPM key release fails, boot stops; plaintext and embedded-key fallbacks are forbidden. The TPM provisioning script verifies the NBKM key ID before writing the combined key-and-salt payload.

Each installation must be provisioned against its own TPM. The CI disk artifact is a provisioning image, not a universal pre-provisioned disk. QEMU+swtpm validates protocol and policy behavior; physical TPM validation remains required.

## Build outputs

Each subsystem's `build/` directory contains generated objects, archives, host tools and EFI/NBM binaries. These are build products, not source modules. The CI disk image and ESP are assembled in the GitHub Actions runner's temporary directory; the current workflow does not retain a release image artifact.

## Trust and artifact responsibilities

| Artifact | Current responsibility | Target policy |
|---|---|---|
| `BOOTX64.EFI` | Minimal transferer | Sole Nebulon executable left unsigned; authenticated by firmware Secure Boot |
| `nebuloader.efi` | Full UEFI manager | Signed, encrypted, authenticated/decrypted by transferer |
| `.nbt` | Boot entries | Signed and verified before parsing/trusting entries |
| `.ncfg` | Boot configuration | Signed and verified; mutable fields narrowly constrained |
| `.nba` | Boot animation | Signed and verified before use |
| `.nbm` | Boot modules | Must be signed and encrypted; decrypt/authenticate, then verify signature before execution |
| `.nkrn` | Kernel payload loaded by NBM | Must be authenticated by boot-side code before execution; kernel source is out of scope for this boot-only workstream |
| `.nbdrv` | Driver payloads | Must be authenticated before execution; driver source is out of scope for this boot-only workstream |
| `Boot.nvtx` | Mutable boot log | Requires a tamper-evident log design; do not treat a mutable log as a signed executable |

## Security design and work plan

See [SECURITY-HARDENING-PLAN.md](SECURITY-HARDENING-PLAN.md) for the audited gaps, target trust chain, vTPM/TPM2 design, folder migration rules, 25 GiB image target and staged acceptance gates.

## Scope guard

The current hardening workstream is limited to `boot/`. It must not modify kernel or driver source trees. Boot-side code may later add validation of kernel/driver payloads without changing their source implementations.
