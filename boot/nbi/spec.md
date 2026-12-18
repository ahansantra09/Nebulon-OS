# Nebulon Boot Image (NBI) Specification

Version 1.0.0

## Purpose
NBI is a standalone still-image container for firmware/boot UI assets. It is not an animation or audio format. Animation remains NBA. NBI v1 deliberately supports a small, deterministic decoder surface: uncompressed 32-bit pixels only.

## Binary layout
All integers are little-endian. The file is exactly a 40-byte header followed by tightly packed pixel bytes; no trailing data is permitted.

| Offset | Size | Field |
|---|---:|---|
| 0 | 4 | Magic: ASCII `NBI1` |
| 4 | 2 | Major version (1) |
| 6 | 2 | Minor version (0) |
| 8 | 4 | Width |
| 12 | 4 | Height |
| 16 | 2 | Pixel format: 1 BGRA8888, 2 RGBA8888 |
| 18 | 2 | Compression: 0 (none) |
| 20 | 4 | Stride, exactly width × 4 |
| 24 | 4 | Pixel-data offset, at least 40 |
| 28 | 4 | Pixel-data byte count, exactly stride × height |
| 32 | 4 | Exact total file size |
| 36 | 4 | Flags/reserved, zero |

Maximum dimensions are 16384 × 16384. Arithmetic is checked before accepting sizes. V1 rejects unknown formats, compression, flags, nonzero reserved data, truncation, and trailing bytes.

## Host tool
The single `nbi` executable supports:
- `nbi build <raw-pixels> <out.nbi> <width> <height>`: wraps tightly packed BGRA8888 raw pixels.
- `nbi validate <file.nbi>`: performs strict structural validation.
- `nbi info <file.nbi>`: prints validated metadata.

The builder accepts raw pixels rather than PNG/JPEG to keep the format module independent of third-party decoders. Input length must be exactly width × height × 4.

## Security and ownership
NBI is a data format, not executable code. Authenticity/confidentiality policy is applied by the owning asset/package trust layer; this format validator does not pretend that structural validation is a signature. Private signing keys must never be embedded in boot assets.

## Module architecture
`include/nbi.h` defines the packed ABI and validator contract; `src/` contains freestanding-safe validation; `tools/nbi/` is the single host CLI; `tests/` contains format tests; the folder Makefile builds `libnbi.a`, `tools/nbi`, and the test binary.
