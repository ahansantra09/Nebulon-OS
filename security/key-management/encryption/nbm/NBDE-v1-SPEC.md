# NBDE v1 — Device-bound NBM envelope

Status: design contract / host packager implementation pending. This format is not
accepted by the boot runtime until the runtime unwrap path and acceptance tests land.

## Purpose

NBDE is an outer device-binding envelope for an existing NBEN v2 encrypted NBM.
It does not replace, modify, or reinterpret NBEN v2. The payload is the complete
NBEN file produced by the existing `nbm-encrypt` tool using the NBKM key file
that is wrapped in this envelope.

Each installation receives a distinct RSA-3072 decrypt-only wrapping key generated
inside its TPM. The private key is non-exportable. Provisioning exports only the
public key and a 16-byte device key identifier.

## Cryptographic construction

- Payload encryption: existing NBEN v2 AES-256-GCM + HKDF-SHA256.
- Wrapped secret: the complete 114-byte NBKM v1 key file (including its salt,
  master key, key identifier and format fields).
- Key wrapping: RSA-3072 OAEP with SHA-256 and MGF1-SHA-256.
- Device key identifier: first 16 bytes of SHA-256 over DER SubjectPublicKeyInfo
  for the TPM wrapping public key.
- A different NBKM key file is generated for each package; never reuse a device's
  NBKM material for another device or artifact.

RSA-3072 OAEP/SHA-256 can carry the 114-byte NBKM structure. The private RSA key
must never be exported or copied into an image, repository, CI artifact, or host
filesystem.

## Container layout

All integer fields are unsigned little-endian. Header is exactly 64 bytes.

| Offset | Size | Field | Required value |
|---:|---:|---|---|
| 0 | 4 | magic | ASCII `NBDE` |
| 4 | 2 | version | 1 |
| 6 | 2 | wrapping algorithm | 1 = RSA-OAEP-SHA256 |
| 8 | 2 | artifact type | 1 = NBM |
| 10 | 2 | header size | 64 |
| 12 | 16 | device key ID | SHA-256(SPKI)[0..15] |
| 28 | 2 | wrapped secret size | 384 for RSA-3072 |
| 30 | 2 | reserved | zero |
| 32 | 8 | payload size | exact byte count of NBEN payload |
| 40 | 24 | reserved | all zero |

The header is followed by exactly 384 bytes of RSA-OAEP ciphertext, then exactly
`payload_size` bytes containing one complete NBEN v2 encrypted NBM. No trailing
bytes are permitted.

## Validation requirements

A parser must reject unknown versions/algorithms/types, non-zero reserved bytes,
incorrect header size, wrong wrapped-secret size, integer overflow, truncated
input, trailing bytes, and a device key ID that does not match the TPM key
selected for decryption. It must verify the NBEN v2 header and AES-GCM tag before
releasing plaintext. It must then verify the NBM signature and structural
constraints before loading executable content.

The outer header is untrusted routing metadata; it is not itself an authenticity
proof. The trusted device-key match, TPM OAEP unwrap, NBEN GCM authentication,
and NBM signature verification are all mandatory. Never trust the outer
payload-size field without checking it against the actual file length.

## Provisioning and rotation

Provisioning creates a unique TPM key per installation. A reinstall or TPM
replacement is a new device identity and requires a newly packaged NBDE artifact.
Rotation must be an explicit operation with an authenticated migration/recovery
path; provisioning must refuse to overwrite persistent handles.

## Compatibility and rollout

- NBEN v2 remains the existing encrypted payload format.
- Existing NBKM v1 key files and existing NBEN v2 tools remain unchanged.
- NBDE v1 is opt-in and must not be silently treated as a plain NBEN file.
- The current boot runtime does not yet unwrap NBDE. Until runtime support is
  implemented and tested, NBDE files are packaging prototypes only and must not
  be used for production boot.
- The legacy shared NBKM TPM provisioning path remains development compatibility
  only; it is not equivalent to per-device wrapping.
