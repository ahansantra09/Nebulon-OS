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
  ncfg/                NCFG library + tools
  nvtx/                NVTX logging (log/)
  nebuloader/          Main boot loader
  security/            Ed25519 signing, verification, TPM
  encryption/          AES-256-GCM encryption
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
| Security | `cd security && make` | `build/lib/libnebcrypto.a`, `build/neb_sign` |
| Encryption | `cd encryption && make` | `build/lib/libnebenc.a` |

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

## Signing

Signing is centralized in `security/Makefile`. **Never** sign in component Makefiles.

```bash
cd security && make sign
```

This signs all components: NBT, NBM, NCFG, NVTX, nebuloader.efi.

### Manual Signing

```bash
security/build/neb_sign \
  -key security/keys/signing.priv.pem \
  -in <input_file> \
  -out <output_file> \
  -raw -verify -secver 1
```

### Verification

```bash
security/build/neb_sign \
  -key security/keys/signing.pub.pem \
  -in <signed_file> \
  -verify
```

## Encryption

Encryption is centralized in `encryption/Makefile`.

```bash
cd encryption && make encrypt
```

Encrypts all NBM modules and nebuloader.efi with AES-256-GCM.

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

## TPM Key Storage

Keys are stored in TPM 2.0 NV indices:

| Index | Purpose |
|-------|---------|
| `0x01800000` | Boot key |
| `0x01800001` | Update key |
| `0x01800002` | User key |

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
- **No sign/encrypt in component Makefiles**: Centralized in `security/` and `encryption/`.
- **Ed25519 signatures**: 64-byte signatures. NEB_SIG_BLOCK is 160 bytes (magic + key_id + sig + secver).
- **NVTX logging only**: Production builds have zero serial output. All diagnostics go to NVTX files on disk.
- **Debug builds**: Use `BUILD_MODE=debug` to enable serial debug output via `DBG_PUTS` macros.
