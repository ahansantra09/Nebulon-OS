# Boot Subsystem

This directory contains the UEFI boot chain, boot formats, boot-time crypto, key-management tooling, build rules and boot specifications.

## Current source layout

```text
boot/
├── nebuloader/       UEFI transferer + Stage-2 manager, wrappers, EFI packer
├── nbt/              Nebulon Boot Table format, parser, tools and tests
├── ncfg/             Nebulon Configuration format, parser, tools and tests
├── nbm/              Nebulon Boot Module runtime, loader library, crypto,
│                     signing/encryption tools and normal/recovery modules
├── nba/              Nebulon Boot Animation format, encoder, verifier and assets
├── key-management/   Development key-generation and key-scanning utilities
├── gnu-efi/          UEFI headers, libraries and build support
├── build/            EFI staging/mount workspace (generated)
├── .nba/             Legacy/working animation assets; audit before migration
├── Boot-flow.md      Existing boot-flow description
├── guidelines.md    Boot engineering guidelines
├── spec.md           Boot subsystem specification
└── VERSION           Boot subsystem version
```

The exact source layout is intentionally retained for now. Makefiles refer to these paths, and moving them before adding compatibility targets would risk breaking the currently passing boot pipeline.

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
