# Nebulon-OS Boot Guidelines

This document describes how to build, test, deploy, sign, encrypt, and run the Nebulon boot chain.

## Architecture

```
Transferer (BOOTX64.EFI)
  └─→ nebuloader.efi (Ed25519 verified)
        └─→ NBT (boot table, signature verified)
              └─→ NCFG (boot config, parsed)
                    └─→ NBM modules (each verified + loaded + executed)
                          └─→ NVTX logging (all events recorded)
```

**Transferer**: UEFI application, root of trust, not signed itself. Loads and verifies nebuloader.efi.

**nebuloader.efi**: Signed boot loader. Parses NBT, NCFG, loads and executes NBM modules.

**NBT** (Nebulon Boot Table): Binary table defining boot entries (name, path, priority, flags, signature).

**NCFG** (Nebulon Config): Key-value config with typed values, 256 sections, Ed25519 signatures.

**NBM** (Nebulon Boot Module): Freestanding ELF-like executables, each with embedded Ed25519 signatures.

**NVTX** (Nebulon Event Log): Append-only file-based event log. Only output channel in production.

## Directory Structure

```
boot/
  spec.md              Full boot specification
  VERSION              Boot bundle version
  Boot-flow.md         Boot flow documentation
  nbt/                 NBT library + tools
  nbm/                 NBM library + tools
    security/          Ed25519 signing, verification (host/ = OpenSSL side)
    encryption/        AES-256-GCM encryption (host/ = OpenSSL side)
  ncfg/                NCFG library + tools
  nvtx/                NVTX logging (log/)
  nebuloader/          Main boot loader
  gnu-efi/             UEFI development headers
  .nba/                NBA (Nebulon Binary Archive) support
```

## Building

### Build Everything (libraries + tools + boot chain)

```bash
# Build libraries first (order matters)
cd boot/nbt && make          # NBT library + mknbt tool
cd boot/nbm && make          # NBM library + mknbm tool + modules
cd boot/ncfg && make         # NCFG library + mkncfg tool + tests

# Build boot chain
cd boot/nebuloader && make   # transferer + nebuloader.efi (auto-signed)
```

### Build Individual Components

| Component | Command | Produces |
|-----------|---------|----------|
| NBT | `cd boot/nbt && make` | `build/lib/libnbt.a`, `build/bin/mknbt` |
| NBM | `cd boot/nbm && make` | `build/lib/libnbm.a`, `build/bin/mknbm`, `build/bin/*.nbm` |
| NCFG | `cd boot/ncfg && make` | `build/lib/libncfg.a`, `build/bin/mkncfg`, `build/bin/test_ncfg` |
| Nebuloader | `cd boot/nebuloader && make` | `build/BOOTX64.EFI`, `build/nebuloader.efi` |
| NBM host tools | (built by `cd boot/nbm && make`) | `build/bin/nbm-sign`, `build/bin/nbm-verify` |
| NBM crypto tools | (built by `cd boot/nbm && make`) | `build/bin/nbm-encrypt`, `build/bin/nbm-decrypt` |

### Build Modes

```bash
make                    # Release (default, no debug output)
make BUILD_MODE=debug   # Debug (serial debug output enabled)
```

## Testing

```bash
cd boot/nbt && make test       # NBT tests (6 tests)
cd boot/ncfg && make test      # NCFG tests (69 tests)
cd security && make test       # Security + signing tests (36 tests)
```

### QEMU Testing

```bash
# Build and deploy everything, then test in QEMU
cd boot/nebuloader && make clean && make

# Deploy to disk image manually
LOOP=$(sudo losetup -fP --show vm/nebulon.img)
sudo mount ${LOOP}p1 /tmp/efi
sudo cp boot/nebuloader/build/BOOTX64.EFI /tmp/efi/EFI/BOOT/
sudo cp boot/nebuloader/build/nebuloader.efi /tmp/efi/EFI/NEBULON/
sudo umount /tmp/efi
sudo losetup -d $LOOP

# Run QEMU
qemu-system-x86_64 \
  -drive if=pflash,format=raw,readonly=on,file=vm/OVMF_CODE.fd \
  -drive if=pflash,format=raw,file=vm/OVMF_VARS.fd \
  -drive format=raw,file=vm/nebulon.img \
  -nographic
```

## Key Management

Keys are organised by **file format**, not by tool or by individual
file: one Ed25519 pair signs *every* `.nbm`, one AES-256 master key
encrypts *every* `.nbm`. Both live under `boot/key-management/`, each
beside the code that generates it:

```text
boot/key-management/
├── security/nbm/
│   ├── keys/    signing.priv.pem (0600), signing.pub.pem
│   └── tools/   keygen.c/h            (linked into nbm-sign)
└── encryption/nbm/
    ├── keys/    encryption.key
    └── tools/   keygen.c/h, nbkm_keyfile.c/h   (linked into nbm-encrypt)
```

`nbm-sign -keygen` and `nbm-encrypt -keygen` link those objects;
`boot/nbm/tools/` holds no key material and no keygen code. Further
formats (`.ncfg`, `.nbt`, …) get their own sibling folders when their
tools gain key generation; today only `nbm` exists.

## Signing

Signing is NBM-only and lives in `boot/nbm/tools/nbm-sign/`. **Never** sign in
component Makefiles — and never in the bootloader: `boot/nbm/security/` is
verify-only, so `nebuloader.efi` can never sign.

```bash
make -C boot/nbm      # builds every NBM tool into boot/nbm/build/bin/
```

### Manual Signing

```bash
boot/nbm/build/bin/nbm-sign \
  -key boot/key-management/security/nbm/keys/signing.priv.pem \
  -in  <module>.nbm \
  -out <module>.nbm
```

`nbm-sign` accepts `.nbm` files only: NBT, NCFG, NVTX and EFI images are
rejected by design. The Ed25519 signature covers the whole image and is
appended as a 160-byte `NEB_SIG_BLOCK`; an existing valid block is replaced,
so re-signing is idempotent. `-keygen <basename>` creates a fresh
`<basename>.priv.pem` (mode 0600) + `<basename>.pub.pem` pair.

### Verification

`nbm-verify` is the standalone verify CLI. By default it runs the
bootloader's own verifier (`neb_verify_nbm()` against the embedded
`TRUSTED_PUBKEY`), so PASS means `nebuloader.efi` will accept the image:

```bash
boot/nbm/build/bin/nbm-verify <module>.nbm
boot/nbm/build/bin/nbm-verify <module>.nbm -key boot/key-management/security/nbm/keys/signing.pub.pem
boot/nbm/build/bin/nbm-verify <module>.nbm -key boot/key-management/security/nbm/keys/signing.pub.pem -internal
```

The trust chain itself is enforced in the bootloader (`libnbm` / `neb_verify`);
see `boot/nbm/spec.md` Part 2.

## Encryption

Encryption is NBM-only and lives in `boot/nbm/tools/nbm-encrypt/` /
`boot/nbm/tools/nbm-decrypt/` (AES-256-GCM). The master key lives at
`boot/key-management/encryption/nbm/keys/encryption.key` (mirrored into `neb_enc_key.h` for the
bootloader). `boot/nbm/encryption/` is decrypt-only, so `nebuloader.efi` can
never encrypt.

```bash
boot/nbm/build/bin/nbm-encrypt -key boot/key-management/encryption/nbm/keys/encryption.key <module>.nbm
boot/nbm/build/bin/nbm-decrypt -key boot/key-management/encryption/nbm/keys/encryption.key <module>.nbm.enc
```

Output is `<module>.nbm.enc` = `[64-byte NBEN header][ciphertext][16-byte GCM
tag]`. Inputs must be `.nbm` (decrypt: `*.nbm.enc`); `nebuloader.efi`, NBT,
NCFG and NVTX files are deliberately rejected — encryption never applies to
them.

## Deployment

### To EFI Partition (FAT32)

```bash
# Via component Makefiles (handles mounting internally)
cd boot/nebuloader && sudo make deploy   # Deploys BOOTX64.EFI + nebuloader.efi + NBT + NBMs
cd boot/nbt && sudo make deploy          # Deploys NBT file
cd boot/nbm && sudo make deploy          # Deploys NBM modules
cd boot/ncfg && sudo make deploy         # Deploys NCFG file
```

### To NXFS Partition

NXFS deployment is handled separately by `tools/nxfs_tool`.

## Disk Layout

```
nebulon.img (25 GB)
├── Partition 1: EFI System (1 GB, FAT32)
│   ├── EFI/BOOT/BOOTX64.EFI          (transferer)
│   ├── EFI/NEBULON/nebuloader.efi     (boot loader)
│   ├── EFI/NEBULON/nebulon.nbt        (boot table)
│   ├── EFI/NEBULON/Nebulon_OS.nbm     (main module)
│   ├── EFI/NEBULON/Recovery.nbm       (recovery module)
│   ├── EFI/NEBULON/Configuration      (NCFG)
│   └── EFI/NEBULON/log/               (NVTX logs)
└── Partition 2: NXFS (24 GB)
```

## Creating NBT/NBM/NCFG

### NBT

```bash
boot/nbt/build/bin/mknbt \
  -o output.nbt \
  -e "EntryName" -p "\EFI\NEBULON\Module.nbm" -a -r \
  -e "Recovery" -p "\EFI\NEBULON\Recovery.nbm" -r
```

Options: `-a` = ACTIVE, `-r` = REQUIRED, `-i` = INIT, `-d` = DEFAULT, `-e` = ENTRY, `-p` = PATH

### NBM

```bash
boot/nbm/build/bin/mknbm input.elf output.nbm
```

### NCFG

```bash
boot/ncfg/build/bin/mkncfg -o Configuration \
  -s Boot -k timeout -v 5 -t int \
  -s Boot -k mode -v normal -t string \
  -s Security -k enforcement -v strict -t string
```

## Version Numbers

| Component | VERSION File | Source Defines |
|-----------|-------------|----------------|
| Boot bundle | `boot/VERSION` | — |
| Nebuloader | `boot/nebuloader/VERSION` | — |
| NBT | `boot/nbt/VERSION` | `NBT_VERSION_MAJOR/MINOR` in `nbt_types.h` |
| NBM | `boot/nbm/VERSION` | `NBM_VERSION_MAJOR/MINOR` in `nbm_types.h` |
| NCFG | `boot/ncfg/VERSION` | `NCFG_VERSION_MAJOR/MINOR` in `ncfg_types.h` |
| NVTX | `log/VERSION` | — |

Update both the VERSION file AND the source defines when bumping versions.

## Code Conventions

- **Freestanding code**: No stdlib, no OpenSSL, no heap. Only `<stdint.h>`, `<string.h>` equivalents.
- **UEFI targets**: Code compiles against gnu-efi headers with `-ffreestanding -fshort-wchar -mno-red-zone`.
- **No sign/encrypt in the bootloader**: sign/encrypt exist only in the host tools under `boot/nbm/tools/` (`nbm-sign`, `nbm-encrypt`, `nbm-decrypt`). `boot/nbm/security/` is verify-only and `boot/nbm/encryption/` is decrypt-only, so `nebuloader.efi` can never sign or encrypt.
- **Ed25519 signatures**: 64-byte signatures. NEB_SIG_BLOCK is 160 bytes (magic + key_id + sig + secver).
- **NVTX logging only**: Production builds have zero serial output. All diagnostics go to NVTX files on disk.
- **Debug builds**: Use `BUILD_MODE=debug` to enable serial debug output via `DBG_PUTS` macros.
