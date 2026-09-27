# Nebulon-OS Build, Sign & Deploy Guidelines

## Overview

Nebulon-OS uses a three-stage boot chain with Ed25519 signature verification at each stage. All binaries on the EFI partition are signed before boot.

## Architecture

```
Transferer (BOOTX64.EFI)          ← Root of trust, NOT signed
  └─ nebuloader.efi                ← Signed (Ed25519, 160-byte sig block appended)
       └─ nebulon.nbt (NBT)        ← Signed
            └─ {GUID}.nbm (NBM)   ← Signed
                 └─ nbkrnl.nkrn (Kernel) → 24 drivers
```

## Key Files

| Component | Source | Output |
|-----------|--------|--------|
| Transferer | `boot/nebuloader/core/transferer.c` | `boot/nebuloader/build/BOOTX64.EFI` |
| Nebuloader | `boot/nebuloader/core/boot.c` + `src/nbm.c` | `boot/nebuloader/build/nebuloader.efi` |
| NBT | `boot/nbt/` | `boot/nbt/build/nebulon.nbt` |
| NBM modules | `boot/nbm/` | `boot/nbm/build/bin/*.nbm` |
| Kernel | `kernel/file/nbkrnl/` | `kernel/file/nbkrnl/build/nbkrnl.nkrn` |
| Ed25519 key | `security/keys/signing.priv.pem` | — |

## Build

```bash
# Build nebuloader (compiles transferer + nebuloader)
make -C boot/nebuloader clean all

# Build NBT
make -C boot/nbt clean all

# Build NBM modules
make -C boot/nbm clean all

# Build kernel
make -C kernel/file/nbkrnl clean all
```

## Deploy (copy unsigned binaries to disk image)

```bash
# Copies BOOTX64.EFI, nebuloader.efi, nebulon.nbt, and .nbm files to EFI partition
make -C boot/nebuloader deploy

# Deploy kernel to NXFS partition
nxfs_tool copy-in vm/nebulon.img /path/to/nbkrnl.nkrn /Nebulon/System32/nbkrnl.nkrn 2099200
```

**IMPORTANT**: Always detach loop devices between deploy and sign steps:
```bash
sudo losetup -D
```

## Sign (append Ed25519 signatures to files on EFI partition)

```bash
# Mounts EFI partition, signs nebuloader.efi, .nbm, .nbt, .nvtx files in-place
make -C security sign
```

### Signing Order (CRITICAL)

1. **Deploy first** (unsigned binaries on disk)
2. **Detact loops**: `sudo losetup -D`
3. **Sign second** (appends 160-byte signature blocks)
4. **Detact loops**: `sudo losetup -D`

The `sign` target in `security/Makefile` handles mounting, signing, and unmounting with loop device cleanup.

### What Gets Signed

| File | Signing Mode | Signed Region |
|------|-------------|---------------|
| `nebuloader.efi` | Full binary | Entire PE + 160-byte sig block |
| `{GUID}.nbm` | Full binary | Full image |
| `Recovery.nbm` | Full binary | Full image |
| `nebulon.nbt` | Full binary | Header + entries + strings |
| `nebuloader.nbt` | Full binary | Full binary |
| `Boot.nvtx` | NVTX header | First 4096 bytes only |

### NEB_SIG_BLOCK Format (160 bytes, appended at end)

```
Offset  Size  Field
0x00    4     magic (0x5349474E = "SIGN")
0x04    1     version (2)
0x05    1     algorithm (0x00=Ed25519)
0x06    2     flags
0x08    8     timestamp (unix epoch)
0x10    8     expiration (unix epoch)
0x18    4     security_version
0x1C    4     signing_count
0x20    8     master_key_id
0x28    8     key_id (first 8 bytes of SHA-512(pubkey))
0x30    4     data_length (signed region size)
0x34    4     reserved (0x4E454253 = "NEBS" commit marker at offset 0x9C=156)
0x38    ...   Ed25519 signature (64 bytes at offset 0x60)
```

## Full Build + Deploy + Sign Workflow

```bash
cd /home/ahansantra09/Nebulon-OS

# 1. Clean and build everything
make -C boot/nebuloader clean all

# 2. Deploy unsigned binaries to disk
sudo losetup -D
make -C boot/nebuloader deploy

# 3. Sign everything on the EFI partition
sudo losetup -D
make -C security sign

# 4. Deploy kernel to NXFS
sudo losetup -D
nxfs_tool copy-in vm/nebulon.img kernel/file/nbkrnl/build/nbkrnl.nkrn \
    /Nebulon/System32/nbkrnl.nkrn 2099200

# 5. Clean up and test
sudo losetup -D
```

## Test in QEMU

```bash
sudo losetup -D
cp /usr/share/edk2/x64/OVMF_VARS.4m.fd /tmp/efivars.fd
timeout 120 qemu-system-x86_64 \
  -drive if=pflash,format=raw,readonly=on,file=vm/OVMF_CODE.fd \
  -drive if=pflash,format=raw,file=/tmp/efivars.fd \
  -drive format=raw,file=vm/nebulon.img,if=ide \
  -machine q35 -m 512M -cpu qemu64 \
  -serial stdio \
  -display none -no-reboot -no-shutdown -d guest_errors
```

Expected output (bootloader is silent; kernel prints):
```
Nebulon-OS Kernel v0.1.0
  Driver subsystem initialized OK
  Total drivers loaded: 24
  Verify pass: 24  fail: 0
[KERNEL] entering halt loop
```

## Disk Image Layout

| Partition | Type | Size | Contents |
|-----------|------|------|----------|
| 1 | EFI System (FAT32) | 1 GB | `EFI/BOOT/BOOTX64.EFI`, `EFI/NEBULON/` (nebuloader, NBT, NBM, NVTX) |
| 2 | NXFS | 24 GB | `/Nebulon/System32/nbkrnl.nkrn` + driver data |

## Debug Mode

To enable debug output in bootloader (serial port):

```bash
# Boot nebuloader with debug prints
make -C boot/nebuloader BUILD_MODE=debug all
```

**WARNING**: The `NBM_DBG_*` macros in `nbm.c` have a known infinite recursion bug when `NEBULON_DEBUG=1` — do NOT use `BUILD_MODE=debug` for nbm.c. Only use it for transferer.c and boot.c.

## Encryption

### Implemented (freestanding, boot-time)

| Module | Location | Algorithm | Status |
|--------|----------|-----------|--------|
| AES-256-CTR | `boot/encryption/aes256.c` | NIST SP 800-38A | Implemented |
| AES-256-GCM | `boot/encryption/gcm.c` | NIST SP 800-38D | Implemented |
| HKDF-SHA256 | `boot/encryption/hkdf.c` | RFC 5869 | Implemented |
| Key management | `boot/encryption/neb_enc_boot.c` | — | Implemented |

### Encryption Architecture

- **Master key** stored in `security/keys/` (or TPM on hardware)
- **HKDF** derives per-file keys from master key + file-specific context
- **AES-256-GCM** provides authenticated encryption (integrity + confidentiality)
- **64-byte encrypted header** prepended to each encrypted file:
  - Magic, version, algorithm ID, key_id, nonce (12 bytes), plaintext/ciphertext sizes, GCM tag

### What Gets Encrypted

| File | Encrypted By | Status |
|------|-------------|--------|
| `.nbm` modules | `encryption/tools/encrypt` | Build-time encrypt available |
| `nebuloader.efi` | `encryption/tools/encrypt` | Build-time encrypt available |
| Kernel (`nbkrnl.nkrn`) | — | Not yet encrypted |
| NBT/NCFG | — | Not encrypted (integrity via signing) |

### Encryption Workflow

```bash
# Encrypt all .nbm files and nebuloader.efi
make -C boot/encryption all
# or directly:
boot/encryption/tools/encrypt --dir boot/nbm/build/bin/
boot/encryption/tools/encrypt --file boot/nebuloader/build/nebuloader.efi
```

### Current Limitations

1. **Decryptor not in bootloader** — the transferer and nebuloader can verify signatures but do NOT currently decrypt files. Encryption is applied at build time but the bootloader loads plaintext files.
2. **NXFS kernel not encrypted** — the kernel on partition 2 is not encrypted.
3. **No TPM integration** — master key is file-based, not hardware-backed.
4. **Freestanding decrypt** — AES-256-GCM decrypt is implemented in `boot/encryption/` but not wired into the NBM loader (`nbm.c`).

### To Enable Full Boot-Time Encryption

Wire `neb_enc_boot.h` into `nbm.c`'s `NbmLoadModule()`:
1. After reading the NBM file into `ImageBuffer`
2. Call `neb_enc_boot_decrypt(ImageBuffer, ImageSize, &plaintext, &plain_size)`
3. Use `plaintext` for signature verification and loading
4. Free the encrypted buffer
