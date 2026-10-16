# Nebulon-OS Boot Guidelines

This document describes how to build, test, deploy, sign, encrypt, and run the Nebulon boot chain.

## Architecture

```
Transferer (BOOTX64.EFI)
  └─→ nebuloader.efi (Ed25519 verified)
        └─→ NBT (boot table, signature verified + parsed)
              └─→ NCFG (boot config, signature verified + parsed)
                    └─→ NBM modules (each verified + loaded + executed)
                          └─→ NVTX logging (all events recorded)
```

**Transferer**: UEFI application, root of trust, not signed itself. Loads and verifies nebuloader.efi.

**nebuloader.efi**: Signed boot loader. Verifies and parses NBT and NCFG, loads and executes NBM modules.

**NBT** (Nebulon Boot Table): Binary table defining boot entries (name, path, priority, flags, signature).

**NCFG** (Nebulon Config): Key-value config with typed values, 64 sections, Ed25519 signatures (sign-only, never encrypted).

**NBM** (Nebulon Boot Module): Freestanding ELF-like executables, each with embedded Ed25519 signatures.

**NBA** (Nebulon Boot Animation): Versioned animation format (NBA2 v2.0) for boot splash playback. The loader verifies the trailing `NEB_SIG_BLOCK` against `NBA_TRUSTED_PUBKEY` and refuses to play unsigned or tampered animations (fail closed).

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
  nba/                 NBA (Nebulon Boot Animation) library + tools
  .nba/                legacy frozen copy of the NBA module (superseded by nba/)
  nvtx/                NVTX logging (log/)
  nebuloader/          Main boot loader
  gnu-efi/             UEFI development headers
```

## Building

### Build Everything (libraries + tools + boot chain)

```bash
# Build libraries first (order matters)
cd boot/nbt && make          # NBT library + mknbt / nbt-sign / nbt-verify
cd boot/nbm && make          # NBM library + mknbm tool + modules
cd boot/ncfg && make         # NCFG library + mkncfg / ncfg-edit / ncfg-view / ncfg-sign / ncfg-verify
cd boot/nba && make          # NBA library + mknba / nba-gen / nba-view / nba-sign / nba-verify

# Build boot chain
cd boot/nebuloader && make   # transferer + nebuloader.efi (auto-signed)
```

### Build Individual Components

| Component | Command | Produces |
|-----------|---------|----------|
| NBT | `cd boot/nbt && make` | `build/lib/libnbt.a`, `build/bin/mknbt`, `build/bin/nbt-sign`, `build/bin/nbt-verify` |
| NBM | `cd boot/nbm && make` | `build/lib/libnbm.a`, `build/bin/mknbm`, `build/bin/*.nbm` |
| NCFG | `cd boot/ncfg && make` | `build/lib/libncfg.a`, `build/bin/mkncfg`, `build/bin/ncfg-edit`, `build/bin/ncfg-view`, `build/bin/ncfg-sign`, `build/bin/ncfg-verify` |
| NBA | `cd boot/nba && make` | `build/lib/libnba.a`, `build/bin/mknba`, `build/bin/nba-gen`, `build/bin/nba-view`, `build/bin/nba-sign`, `build/bin/nba-verify` |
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
cd boot/nbt && make test       # NBT master test suite (library + tool checks)
cd boot/ncfg && make test      # NCFG master test suite (198 checks: library + tool binaries)
cd boot/nbm && make test       # NBM master suite incl. security (107 checks)
cd boot/nba && make test       # NBA master test suite (216 checks: library + tool binaries)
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
file: one Ed25519 pair signs *every* `.nbm`, another Ed25519 pair
signs *every* `.nbt`, a third signs *every* `.ncfg`, a fourth signs
*every* `.nba`, and one AES-256 master key encrypts *every* `.nbm`.
All live under `boot/key-management/`, each beside the code that
generates it:

```text
boot/key-management/
├── security/
│   ├── common/tools/  pem.c/h                  (shared PEM pair writer)
│   ├── nbm/
│   │   ├── keys/    signing.priv.pem (0600), signing.pub.pem
│   │   └── tools/   keygen.c/h                (linked into nbm-sign)
│   ├── nbt/
│   │   ├── keys/    signing.priv.pem (0600), signing.pub.pem
│   │   └── tools/   keygen.c/h                (linked into nbt-sign)
│   ├── ncfg/
│   │   ├── keys/    signing.priv.pem (0600), signing.pub.pem
│   │   └── tools/   keygen.c/h                (linked into ncfg-sign)
│   └── nba/
│       ├── keys/    signing.priv.pem (0600), signing.pub.pem
│       └── tools/   keygen.c/h                (linked into nba-sign)
└── encryption/nbm/
    ├── keys/    encryption.key
    └── tools/   keygen.c/h, nbkm_keyfile.c/h   (linked into nbm-encrypt)
```

`nbm-sign -keygen`, `nbt-sign -keygen`, `ncfg-sign -keygen`,
`nba-sign -keygen` and `nbm-encrypt -keygen`
link those objects; `boot/nbm/tools/`, `boot/nbt/tools/`,
`boot/ncfg/tools/` and `boot/nba/tools/` hold no
key material and no key-generation code. Each pair's raw public key
is embedded in `boot/nbm/security/src/neb_verify.c` as its format's
anchor (`TRUSTED_PUBKEY`, `NBT_TRUSTED_PUBKEY`,
`NCFG_TRUSTED_PUBKEY`, `NBA_TRUSTED_PUBKEY`). Further formats get
their own sibling folders the same way; `nbm`, `nbt`, `ncfg` and
`nba` exist today.

## Signing

Signing is per file format: `boot/nbm/tools/nbm-sign/` owns `.nbm`,
`boot/nbt/tools/nbt-sign/` owns `.nbt`,
`boot/ncfg/tools/ncfg-sign/` owns `.ncfg`, and
`boot/nba/tools/nba-sign/` owns `.nba`. **Never** sign in
component Makefiles — and never in the bootloader: `boot/nbm/security/` is
verify-only, so `nebuloader.efi` can never sign.

```bash
make -C boot/nbm      # builds every NBM tool into boot/nbm/build/bin/
make -C boot/nbt      # builds mknbt / nbt-sign / nbt-verify into boot/nbt/build/bin/
make -C boot/ncfg     # builds mkncfg / ncfg-edit / ncfg-view / ncfg-sign / ncfg-verify
make -C boot/nba      # builds mknba / nba-gen / nba-view / nba-sign / nba-verify
```

### Manual Signing

```bash
boot/nbm/build/bin/nbm-sign \
  -key boot/key-management/security/nbm/keys/signing.priv.pem \
  -in  <module>.nbm \
  -out <module>.nbm

boot/nbt/build/bin/nbt-sign \
  -key boot/key-management/security/nbt/keys/signing.priv.pem \
  -in  <table>.nbt

boot/ncfg/build/bin/ncfg-sign \
  -key boot/key-management/security/ncfg/keys/signing.priv.pem \
  -in  <config>.ncfg

boot/nba/build/bin/nba-sign \
  -key boot/key-management/security/nba/keys/signing.priv.pem \
  -in  <animation>.nba
```

Each tool accepts its own format's files only: `nbm-sign` rejects
NBT/NCFG/NVTX/EFI images and `nbt-sign` rejects `.nbm` and everything
else — the formats do not share tools or keys. The Ed25519 signature
covers the whole file (for `.nba`: the whole image, i.e.
`[0..total_size)`) and is appended as a 160-byte `NEB_SIG_BLOCK`;
an existing valid block is replaced, so re-signing is idempotent.
`-keygen <basename>` creates a fresh `<basename>.priv.pem` (mode
0600) + `<basename>.pub.pem` pair. Editing a table with `mknbt`
drops its signature — re-sign (or `make -C boot/nbt sign` /
`make -C boot/nbt deploy`) before booting. `.ncfg` files work the
same way: an `ncfg-edit` save (or any new `mkncfg` output) is
unsigned until `ncfg-sign` runs — `make -C boot/ncfg sign` /
`make -C boot/ncfg deploy` do both. An `.nba` rebuilt by `mknba`
is unsigned until `nba-sign` runs — `make -C boot/nba sign` /
`make -C boot/nba deploy` do both.

### Verification

`nbm-verify`, `nbt-verify` and `nba-verify` are the standalone verify
CLIs. By default each runs the bootloader's own verifier
(`neb_verify_nbm()` / `neb_verify_nbt()` / `neb_verify_nba()` against
the embedded `TRUSTED_PUBKEY` / `NBT_TRUSTED_PUBKEY` /
`NBA_TRUSTED_PUBKEY`), so PASS means `nebuloader.efi` will accept the
file:

```bash
boot/nbm/build/bin/nbm-verify <module>.nbm
boot/nbm/build/bin/nbm-verify <module>.nbm -key boot/key-management/security/nbm/keys/signing.pub.pem
boot/nbm/build/bin/nbm-verify <module>.nbm -key boot/key-management/security/nbm/keys/signing.pub.pem -internal

boot/nbt/build/bin/nbt-verify <table>.nbt
boot/nbt/build/bin/nbt-verify <table>.nbt -key boot/key-management/security/nbt/keys/signing.pub.pem

boot/nba/build/bin/nba-verify <animation>.nba
boot/nba/build/bin/nba-verify <animation>.nba -key boot/key-management/security/nba/keys/signing.pub.pem
```

NBM and NBT are verified cryptographically before use — in the
bootloader (`libnbm` / `neb_verify`); see `boot/nbm/spec.md` Part 2
and `boot/nbt/spec.md`. `.nba` animations are verified the same way,
inside `NbaDisplayShow()` / `NbaDisplayEmbedded()` before a frame is
decoded; a failed check halts display with `EFI_SECURITY_VIOLATION`.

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
cd boot/nba && sudo make deploy          # Builds + signs the splash, deploys as EFI/NEBULON/display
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
│   ├── EFI/NEBULON/display           (NBA boot animation, signed)
│   └── EFI/NEBULON/log/               (NVTX logs)
└── Partition 2: NXFS (24 GB)
```

## Creating NBT/NBM/NCFG/NBA

### NBT

```bash
boot/nbt/build/bin/mknbt create output.nbt
boot/nbt/build/bin/mknbt add output.nbt \
  --name "Nebulon"  --nbm "manifest/Nebulon_OS.nbm" --priority 1 --active
boot/nbt/build/bin/mknbt add output.nbt \
  --name "Recovery" --nbm "manifest/Recovery.nbm"   --priority -1 --recovery
boot/nbt/build/bin/nbt-sign \
  -key boot/key-management/security/nbt/keys/signing.priv.pem \
  -in  output.nbt
```

Entry flags: `--active`, `--default`, `--recovery`. Editing an
existing table: `mknbt update|remove|list <file.nbt>` (re-sign after
any edit).

### NBM

```bash
boot/nbm/build/bin/mknbm input.elf output.nbm
```

### NCFG

```bash
# config.ini:
#   [Boot]
#   fail = 0
#   boot = normal
boot/ncfg/build/bin/mkncfg config.ini output.ncfg --mutable Boot.fail
boot/ncfg/build/bin/ncfg-sign \
  -key boot/key-management/security/ncfg/keys/signing.priv.pem \
  -in  output.ncfg
boot/ncfg/build/bin/ncfg-verify output.ncfg     # PASS = nebuloader accepts it
```

`--mutable Boot.fail` marks the fail counter runtime-writable: its
strings move into the mutable region, so the loader can increment
the value in place without breaking the signature. Edit an existing
file with `ncfg-edit`, inspect with `ncfg-view`, and re-sign after
every save.

### NBA

```bash
# <frames>/metadata.ini: frame_count = 600, fps = 60
# <frames>/frames/frame_0001.png ... frame_0600.png
boot/nba/build/bin/mknba <frames>/ output.nba \
  --keyframe-interval 60 --tile-size 32 --verify
boot/nba/build/bin/nba-sign \
  -key boot/key-management/security/nba/keys/signing.priv.pem \
  -in  output.nba
boot/nba/build/bin/nba-verify output.nba   # PASS = nebuloader accepts it
```

`mknba` encodes PNG frames into the NBA2 format (dirty rectangles,
RLE/DEFLATE); `nba-gen` writes synthetic fixtures without libpng;
`nba-view` inspects files (default / `--raw` / `--json`). An
animation rebuilt by `mknba` is unsigned until `nba-sign` runs —
`make -C boot/nba sign` and `make -C boot/nba deploy` do both
(the deployed file lands at `EFI/NEBULON/display`, the path
`NbaDisplayShow()` reads). For an embedded (obfuscated) splash,
sign AFTER `mknba --obfuscate`: the loader verifies the embedded
byte form before deobfuscating.

## Version Numbers

| Component | VERSION File | Source Defines |
|-----------|-------------|----------------|
| Boot bundle | `boot/VERSION` | — |
| Nebuloader | `boot/nebuloader/VERSION` | — |
| NBT | `boot/nbt/VERSION` | `NBT_VERSION_MAJOR/MINOR` in `nbt_types.h` |
| NBM | `boot/nbm/VERSION` | `NBM_VERSION_MAJOR/MINOR` in `nbm_types.h` |
| NCFG | `boot/ncfg/VERSION` | `NCFG_VERSION_MAJOR/MINOR` in `ncfg_types.h` |
| NBA | `boot/nba/VERSION` | `NBA_VERSION_MAJOR/MINOR` in `nba.h` |
| NVTX | `log/VERSION` | — |

Update both the VERSION file AND the source defines when bumping versions.

## Code Conventions

- **Freestanding code**: No stdlib, no OpenSSL, no heap. Only `<stdint.h>`, `<string.h>` equivalents.
- **UEFI targets**: Code compiles against gnu-efi headers with `-ffreestanding -fshort-wchar -mno-red-zone`.
- **No sign/encrypt in the bootloader**: sign/encrypt exist only in the host tools under `boot/nbm/tools/` (`nbm-sign`, `nbm-encrypt`, `nbm-decrypt`), `boot/nbt/tools/` (`nbt-sign`), `boot/ncfg/tools/` (`ncfg-sign`) and `boot/nba/tools/` (`nba-sign`). `boot/nbm/security/` is verify-only and `boot/nbm/encryption/` is decrypt-only, so `nebuloader.efi` can never sign or encrypt.
- **Ed25519 signatures**: 64-byte signatures. NEB_SIG_BLOCK is 160 bytes (magic + key_id + sig + secver).
- **NVTX logging only**: Production builds have zero serial output. All diagnostics go to NVTX files on disk.
- **Debug builds**: Use `BUILD_MODE=debug` to enable serial debug output via `DBG_PUTS` macros.
