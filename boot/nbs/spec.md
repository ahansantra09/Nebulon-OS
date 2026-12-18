# Nebulon Boot Sound (NBS) Specification

Version 1.0.0

## Purpose
NBS is a standalone short-form audio asset container for boot-time sounds. It is separate from NBA animation and NBI still images. V1 uses uncompressed signed 16-bit little-endian PCM so a small early-boot playback path can decode it without codec libraries.

## Binary layout
All integers are little-endian. A 40-byte header is followed by exactly the declared sample payload; trailing bytes are invalid.

| Offset | Size | Field |
|---|---:|---|
| 0 | 4 | Magic: ASCII `NBS1` |
| 4 | 2 | Major version (1) |
| 6 | 2 | Minor version (0) |
| 8 | 2 | Codec: 1 = signed PCM S16LE |
| 10 | 2 | Channels: 1 mono or 2 stereo |
| 12 | 4 | Sample rate, 8000–192000 Hz |
| 16 | 2 | Bits per sample: 16 |
| 18 | 2 | Block alignment: channels × 2 |
| 20 | 4 | Byte rate: sample rate × block alignment |
| 24 | 4 | Sample-data offset, at least 40 |
| 28 | 4 | Sample-data size |
| 32 | 4 | Exact total file size |
| 36 | 4 | Flags/reserved, zero |

Payload length must be nonzero and a whole number of PCM frames. V1 rejects unknown codecs, channel counts, sample rates, inconsistent rates/alignment, reserved bits, truncation, and trailing data.

## Host tool
The single `nbs` executable supports:
- `nbs build <raw-s16le.pcm> <out.nbs> <sample-rate> <channels>`: wraps raw signed 16-bit little-endian PCM.
- `nbs validate <file.nbs>`: performs strict structural validation.
- `nbs info <file.nbs>`: prints validated metadata.

The builder accepts raw PCM to keep this module independent of WAV/audio codec libraries.

## Security and ownership
NBS contains data, not executable code. Authenticity/confidentiality is the responsibility of the asset/package trust layer; successful structural validation is not proof of a signature. Playback must be optional and failure must not block boot.

## Module architecture
`include/nbs.h` defines the packed ABI and validator contract; `src/` contains freestanding-safe validation; `tools/nbs/` is the single host CLI; `tests/` contains format tests; the folder Makefile builds `libnbs.a`, `tools/nbs`, and the test binary.
