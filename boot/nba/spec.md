# Nebulon Boot Animation (NBA) Specification


> **Implementation alignment note (2026-12-06):** This document remains the binary-format reference. Current boot flow, trust policy, key-management paths, build order and deployment status are maintained in `boot/README.md`, `boot/Boot-flow.md`, `boot/guidelines.md` and `boot/SECURITY-HARDENING-PLAN.md`. Shared cryptographic source is under `security/crypto/`; key-management source is under `security/key-management/`. Current runtime policy requires encrypted NBEN containers for Stage-2 and NBM; plaintext fallback is rejected. The convenience deploy targets currently copy plaintext outputs and are not secure deployment paths.

## Overview

Nebulon Boot Animation (NBA) defines the binary `.nba` file format for
boot-splash playback: a versioned frame animation with
dirty-rectangle updates, RLE/DEFLATE compression and fail-closed
signature verification. `nebuloader.efi` displays it during boot and
refuses to play an animation it cannot authenticate.

`.nba` files are **signed, not encrypted**: a detached 160-byte
Ed25519 `NEB_SIG_BLOCK` trailer authenticates the whole image. See
[Signing](#signing).

## File Format

```
+-----------------------------+
| NBA_HEADER                  |   48 bytes
+-----------------------------+
| NBA_INDEX_ENTRY[frame_cnt]  |   16 bytes each
+-----------------------------+
| Frame payloads              |   variable, in index order
|   uint16 rect_count         |
|   NBA_RECT_HEADER[rect_cnt] |   12 bytes each
|   pixel data                |   sum of data_size
+-----------------------------+
| NEB_SIG_BLOCK (optional)    |  160 bytes  (appended by nba-sign)
+-----------------------------+
```

On disk an unsigned image is exactly `header.total_size` bytes; a
signed file is `header.total_size + 160`. `header.total_size` covers
everything except the trailer — the trailer is never part of the
image it authenticates.

## NBA_HEADER (48 bytes)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | magic | `0x3241424E` ("NBA2") |
| 0x04 | 2 | version_major | `2` |
| 0x06 | 2 | version_minor | `0` |
| 0x08 | 2 | width | Pixels, 1..8192 |
| 0x0A | 2 | height | Pixels, 1..8192 |
| 0x0C | 4 | frame_count | Number of index entries |
| 0x10 | 2 | fps | Playback rate |
| 0x12 | 1 | pixel_format | 0 = BGRA8888 |
| 0x13 | 1 | compression | 0 = none, 1 = RLE, 2 = DEFLATE |
| 0x14 | 2 | keyframe_interval | Frames between keyframes |
| 0x16 | 4 | index_offset | Frame index offset (usually 48) |
| 0x1A | 4 | data_offset | Frame payload offset |
| 0x1E | 4 | total_size | Image size, excludes the trailer |
| 0x22 | 14 | reserved | Zero-filled |

NBA has no mutable region, no CRC and no in-file signature state;
reserved bytes stay zero.

## NBA_INDEX_ENTRY (16 bytes each)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | offset | Payload offset (≥ data_offset) |
| 0x04 | 4 | size | Payload bytes (≥ 2) |
| 0x08 | 2 | frame_type | 0 = keyframe, 1 = delta |
| 0x0A | 2 | rect_count | ≤ 4096, must equal payload rect_count |
| 0x0C | 4 | flags | Reserved, zero-filled |

## NBA_RECT_HEADER (12 bytes each)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 2 | x | Left edge |
| 0x02 | 2 | y | Top edge |
| 0x04 | 2 | width | Rect width |
| 0x06 | 2 | height | Rect height |
| 0x08 | 4 | data_size | Compressed pixel bytes |

### Pixel Formats

| Value | Name | Description |
|-------|------|-------------|
| 0 | BGRA8888 | 32-bit BGRA, little-endian, 4 bytes/pixel |

### Compression

| Value | Name | Description |
|-------|------|-------------|
| 0 | NONE | Raw BGRA8888, `data_size = w × h × 4` |
| 1 | RLE | Control-byte runs |
| 2 | DEFLATE | Raw zlib stream, `windowBits = -15` |

RLE control byte: `0x00..0x7F` is a literal run of `ctrl + 1` pixels
followed by `count × 4` BGRA bytes; `0x80..0xFF` is a repeat run of
`(ctrl - 0x80) + 1` pixels of the single BGRA value that follows.

A keyframe clears the target buffer before drawing; delta frames draw
only their rectangles on top of the previous state.

## Signing

`.nba` files are signed with the one Ed25519 key pair that belongs to
the NBA format:

```
security/key-management/security/nba/keys/signing.priv.pem   (0600)
security/key-management/security/nba/keys/signing.pub.pem
```

The matching raw public key is embedded in the bootloader as
`NBA_TRUSTED_PUBKEY` (`security/crypto/verification/src/neb_verify.c`),
accessed through `neb_verify_nba_trusted_pubkey()` — distinct from
the `.nbm`, `.nbt` and `.ncfg` anchors, so a signature for one format
is never accepted for another.

### NEB_SIG_BLOCK (160 bytes, appended at EOF)

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0x00 | 4 | algorithm | 3 = Ed25519 |
| 0x04 | 2 | key_version | Key version (1) |
| 0x06 | 2 | security_version | Security version (1) |
| 0x08 | 8 | key_id | First 8 bytes of SHA-256(raw public key) |
| 0x10 | 8 | timestamp | Signing time (UTC) |
| 0x18 | 8 | expiration | 0 = never expires |
| 0x20 | 32 | data_hash | SHA-256 of the signed region |
| 0x40 | 64 | signature | Ed25519 over (metadata hash ‖ data hash) |
| 0x80 | 2 | flags | Block flags |
| 0x82 | 30 | reserved | Reserved |
| 0x9C | 4 | commit_marker | `0x4E454253` ("NEBS") |

### Signed region

NBA signs the **whole image**, nbt-style: the region is
`[0 .. size - 160)` of the file as read — `total_size` bytes of an
untouched file. There is no `mutable_offset` and no per-header region
field; the trailer's position (last 160 bytes) is the only thing that
defines the split.

`nba-sign` therefore refuses any input whose
`header.total_size` (u32 @0x1E) does not equal the image length: an
edited image must be rebuilt with `mknba`, not re-signed.
`neb_verify_nba()` requires `size >= 48 + 160` and returns
`NEB_VERIFY_NOT_SIGNED` below that, otherwise `BAD_COMMIT` /
`BAD_ALGORITHM` / `TAMPERED` / `BAD_SIGNATURE` in that order.

### Boot-time verification (fail-closed)

`NbaDisplayShow()` reads `EFI/NEBULON/display`, verifies the trailer
with `neb_verify_nba()` and only then decodes frames; any failure
returns `EFI_SECURITY_VIOLATION` and display halts.
`NbaDisplayEmbedded()` verifies the raw embedded byte form **before**
deobfuscating, then decodes; a missing embedded blob stays soft
(`EFI_UNSUPPORTED`) so systems without a splash still boot.

If the splash is embedded via `mknba --obfuscate`, sign **after**
obfuscating: the loader verifies the embedded bytes, so the
signature must cover the obfuscated form.

### Re-signing rules

- `nba-sign` is idempotent: an existing valid trailer is replaced
  (`re-sign: replacing existing`);
- a trailer whose `data_hash` no longer matches the image is refused
  with `modified after signing` — rebuild, don't bypass;
- re-signing with a different key replaces the trailer entirely
  (the old `key_id` goes away with it);
- a fresh `mknba`/`nba-gen` output is always unsigned.

## Validation

`nba_validate()` (`libnba.a`) is the single structural validator —
the signer, the verifier, the viewer and the tools all run it. Checks,
in order:

1. magic == `NBA2` → `INVALID_MAGIC`
2. version_major == 2 → `INVALID_VERSION`
3. 1 ≤ width/height ≤ 8192 → `INVALID_DIMENSIONS`
4. `total_size == size` **exactly** → `SIZE_MISMATCH`
5. `index_offset ≥ 48` and inside the image → `INVALID_OFFSET`
6. `data_offset > index_offset`, `≤ size` → `INVALID_OFFSET` /
   `DATA_TRUNCATED`
7. index extent `index_offset + frame_count×16 ≤ data_offset` →
   `INVALID_OFFSET`
8. per entry: `offset ≥ data_offset`, `offset + size ≤ total_size`,
   `rect_count ≤ 4096`, `size ≥ 2` → `INVALID_OFFSET` /
   `DATA_TRUNCATED` / `TOO_MANY_RECTS`
9. payload `rect_count` == entry `rect_count` → `INVALID_RECT`
10. rectangle walk: every rect inside `width×height`, every
    `data_size` inside the payload, and the walk consumes
    `entry.size` exactly → `INVALID_RECT` / `DATA_TRUNCATED`

The caller strips the trailer: the image passed to `nba_validate()`
must be exactly `total_size` bytes (a full signed file fails rule 4
with `SIZE_MISMATCH` — that is the format's split contract, not a
bug). The function is freestanding-safe: no I/O, no allocation, only
literal reason strings, and byte-wise reads of unaligned fields.

The loader re-checks bounds again while decoding; `mknba --verify`
and `nba-verify` run this validator on every file they touch.

## Constraints

| Property | Value |
|----------|-------|
| Header size | 48 B |
| Index entry size | 16 B |
| Rect header size | 12 B |
| Max width / height | 8192 px |
| Max rects per frame | 4096 |
| Signature trailer | 160 B (external, see `boot/spec.md` §2.1) |

## API

`boot/nba/include/nba.h` (public):

| Function | Purpose |
|----------|---------|
| `nba_validate(data, size, &reason)` | Full structural validation of an image (see [Validation](#validation)); on failure returns the exact `NBA_ERROR_CODE` and a static reason string |
| `nba_error_string(code)` | Human-readable string for any `NBA_ERROR_CODE` |

Encoding lives in `mknba` (libpng + dirty-rectangle + RLE/DEFLATE);
frame decoding lives in the loader (`boot/nebuloader/src/nba.c` +
`src/inflate.c`) — `libnba.a` carries only the format definition,
validation and error strings, and is linked into both the host tools
and `nebuloader.efi`.

## Error Codes

| Code | Name | Description |
|------|------|-------------|
| 0 | NBA_SUCCESS | Success |
| 1 | NBA_ERROR_INVALID_PARAMETER | Invalid parameter |
| 2 | NBA_ERROR_OUT_OF_MEMORY | Out of memory |
| 3 | NBA_ERROR_FILE_NOT_FOUND | File not found |
| 4 | NBA_ERROR_FILE_READ_FAILED | File read failed |
| 5 | NBA_ERROR_FILE_WRITE_FAILED | File write failed |
| 6 | NBA_ERROR_INVALID_MAGIC | Invalid NBA magic |
| 7 | NBA_ERROR_INVALID_VERSION | Unsupported version |
| 8 | NBA_ERROR_INVALID_DIMENSIONS | Invalid width/height |
| 9 | NBA_ERROR_INVALID_OFFSET | Invalid file offset |
| 10 | NBA_ERROR_INVALID_RECT | Invalid rectangle |
| 11 | NBA_ERROR_INTEGER_OVERFLOW | Integer overflow |
| 12 | NBA_ERROR_DATA_TRUNCATED | Data truncated |
| 13 | NBA_ERROR_BUFFER_TOO_SMALL | Buffer too small |
| 14 | NBA_ERROR_COMPRESSION_FAILED | Compression failed |
| 15 | NBA_ERROR_DECOMPRESSION_FAILED | Decompression failed |
| 16 | NBA_ERROR_INVALID_FRAME_TYPE | Invalid frame type |
| 17 | NBA_ERROR_TOO_MANY_RECTS | Too many rectangles |
| 18 | NBA_ERROR_SIZE_MISMATCH | Header total_size does not match image length |

## Tools

Every tool lives in `boot/nba/tools/<tool>/{include,src}` (private
headers + sources), shares `tools/common/include/toolver.h` for its
`NBA_TOOL_VERSION` string (2.0.0, tracking format v2.0), and is
installed into the repository root `tools/`:

| Tool | Purpose |
|------|---------|
| `mknba` | Build a `.nba` from a PNG directory (`metadata.ini` + `frames/*.png`). `--keyframe-interval`, `--tile-size`, `--verify` (structural self-check after encoding), `--obfuscate` (XOR the pixel stream for the embedded path), `--info <file>` inspects an existing file. Output is always unsigned. |
| `nba-gen` | Synthetic fixture generator (no libpng): `nba-gen <out> [width height frames fps]`. |
| `nba-view` | Inspect a `.nba`: default view (header + signature status), `--raw`, `--json`. The trailer is stripped before validation, so the image half is what gets checked. |
| `nba-sign` | Append the `NEB_SIG_BLOCK` (Ed25519) over the whole image. `-in <file> -key <priv.pem>`, `-out <file>` signs a copy, `-keygen <basename>` generates the format's key pair. Refuses non-`.nba` input and images whose trailer no longer matches (`modified after signing`). |
| `nba-verify` | Check a signature. By default it runs `neb_verify_nba()` — the very routine the loader runs — so `PASS` means the boot will accept the file. `-key <pub.pem>` verifies against an explicit key instead. Exit 0 = pass, 1 = fail, 2 = usage/geometry/I-O error. |

The key generation code itself lives in
`security/key-management/security/nba/tools/`; `nba-sign -keygen` links
it.

## Build

```bash
make          # libnba.a + all five host tools (host-only: the
              # loader compiles/links the verify path itself)
make test     # build + run boot/nba/tests/test_nba.c against the
              # real tool binaries in build/bin
make install  # copy the tools into <root>/tools
make splash   # mknba Boot_Screen/ -> build/splash.nba (signed later)
make sign     # sign build/splash.nba + module-root *.nba images
make verify   # structure + signature of build/splash.nba
make deploy   # splash -> sign -> verify, copy to EFI/NEBULON/display
make clean    # Clean build artifacts
make rebuild  # Full rebuild
```

`sign` skips files whose first four bytes are not `NBA2` with a
message — the committed `splash*.nba` files in the module root may be
Git LFS pointer stubs on machines without git-lfs, and a stub is not
an image. `sign` depends on `splash` and `verify` on `sign`, so the
chain (`deploy`) always ends with a verified file.

## Tests

`boot/nba/tests/test_nba.c` is the single master suite (root
`tests/test_nba` holds the binary only), 216 checks. Part A exercises
the library in-process — format constants and every field offset, the
error strings, a hand-built 352-byte fixture image mutated field by
field through `nba_validate()`, and the signing contract (anchor
identity and distinctness, whole-image sign/verify, unsigned /
tampered / marker / algorithm / hash / signature / junk-append /
foreign-key rejections with the exact `NEB_VERIFY_RESULT`, cross-format
refusal). Part B runs the five real tool binaries as child processes
with positive and negative cases for each, including the
`mknba → nba-sign → nba-verify` encoder chain against real PNG
frames and `nba-sign -keygen`'s 0600 private-key mode.

## Legacy Copy and Dead Code

- `boot/.nba/` is the pre-treatment copy of this module, kept frozen
  for reference. `boot/nba/` is the canonical tree; the loader and
  every doc point here.
- `boot/nba/src/nba_aes.{c,h}` is dead code: NBA has no encryption,
  and nothing links it. It is kept for reference and reported as
  unused; do not wire it in without a format decision.
