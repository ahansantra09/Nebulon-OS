# NBDE v1 — Device-bound boot-artifact envelope

Status: implemented in the host packager, TPM provisioning utility, transferer and NBM loader. QEMU/swtpm acceptance has passed for Stage-2, normal NBM and recovery NBM. Physical TPM validation and production key rotation remain outstanding.

## Purpose

NBDE is an outer device-binding envelope for a complete NBEN v2 encrypted boot artifact. It does not replace, modify, or reinterpret NBEN v2. NBEN remains responsible for AES-256-GCM payload confidentiality and integrity; NBDE protects the NBKM v1 data-encryption key for one TPM identity.

Supported artifact types:
- 1 — NBM module (.nbm).
- 2 — Stage-2 EFI image (nebuloader.efi).

Each installation receives a distinct RSA-3072 decrypt-only wrapping key generated inside its TPM. The private key is non-exportable. Only the public PEM and a 16-byte device key ID are exported.

## Cryptographic construction

- Payload encryption: existing NBEN v2 AES-256-GCM + HKDF-SHA256.
- Wrapped secret: the complete 114-byte NBKM v1 key file.
- Key wrapping: RSA-3072 OAEP with SHA-256 and MGF1-SHA-256.
- Device key identifier: first 16 bytes of SHA-256 over DER SubjectPublicKeyInfo for the TPM wrapping public key.
- Each artifact gets a fresh NBKM key file and salt. Stage-2, normal NBM and recovery NBM do not share a data-encryption key.
- TPM RSA decrypt object and device-ID NV index are both authorized by the device's SHA-256 PCR 7 policy.

The private RSA key must never be exported or copied into an image, repository, CI artifact, or host filesystem.

## Container layout

All integer fields are unsigned little-endian. Header is exactly 64 bytes.

| Offset | Size | Field | Required value |
|---:|---:|---|---|
| 0 | 4 | magic | ASCII NBDE |
| 4 | 2 | version | 1 |
| 6 | 2 | wrapping algorithm | 1 = RSA-OAEP-SHA256 |
| 8 | 2 | artifact type | 1 = NBM; 2 = EFI Stage-2 |
| 10 | 2 | header size | 64 |
| 12 | 16 | device key ID | SHA-256(SPKI)[0..15] |
| 28 | 2 | wrapped secret size | 384 for RSA-3072 |
| 30 | 2 | reserved | zero |
| 32 | 8 | payload size | exact byte count of NBEN payload |
| 40 | 24 | reserved | all zero |

The header is followed by exactly 384 bytes of RSA-OAEP ciphertext, then exactly payload_size bytes containing one complete NBEN v2 encrypted artifact. No trailing bytes are permitted.

## Provisioning and boot validation

The provision-device-wrapping-key.sh utility:
1. Creates a TPM-resident RSA-3072 storage parent and decrypt-only child.
2. Binds the child key's authPolicy to the current SHA-256 PCR 7 state.
3. Persists the child at handle 0x81010002; the private part never leaves the TPM.
4. Exports the public PEM and computes the 16-byte device key ID.
5. Stores that ID at NV index 0x01800007 with the same PCR 7 policy for reads.

At boot, NebTpmUnwrapDeviceKey:
1. Starts a TPM policy session and applies PolicyPCR to PCR 7.
2. Reads the device key ID from PCR-protected NV index 0x01800007.
3. Rejects a package whose device key ID does not match the TPM-protected value.
4. Starts a fresh PCR 7 policy session and performs RSA-OAEP-SHA256 decryption using the non-exportable key at 0x81010002.
5. Returns the NBKM key file only after the TPM command succeeds.

The transferer accepts NBDE type 2 for Stage-2; the NBM loader accepts NBDE type 1 for NBM. Plain NBEN and plaintext artifacts are rejected by both runtime paths. NBEN v2 header validation and AES-GCM authentication are mandatory after unwrapping; Stage-2/NBM signature and structural checks remain mandatory before execution.

## Validation requirements

A parser must reject unknown versions, algorithms or artifact types; non-zero reserved bytes; incorrect header size; wrong wrapped-secret size; integer overflow; truncated input; trailing bytes; and a device key ID that does not match the TPM-protected ID. It must validate the NBKM v1 structure and key ID, then validate the NBEN v2 header and AES-GCM tag before releasing plaintext. It must verify the artifact signature and structural constraints before execution.

The outer header is untrusted routing metadata; it is not itself an authenticity proof. TPM identity matching, TPM OAEP unwrap, NBEN GCM authentication, and artifact signature verification are all mandatory.

## Compatibility and rollout

- NBEN v2 and NBKM v1 formats remain unchanged.
- NBDE v1 is the required format for current boot artifacts.
- Current transferer and NBM loader do not accept legacy NBEN-only or plaintext fallback paths.
- The old shared encryption.key is not consumed by the current NBDE boot path. It is a development-era artifact and must not be used for production releases.
- CI QEMU/swtpm tests exercise device-unique provisioning, Stage-2 NBDE, normal NBM NBDE, recovery NBM NBDE and full boot handoff.
- Physical TPM validation, authenticated key rotation/revocation and production key custody remain required before release.

## Rotation

A reinstall or TPM replacement is a new device identity and requires newly packaged artifacts. Rotation must provision a new TPM object and new envelope through an authenticated migration/recovery procedure. Provisioning refuses to overwrite existing persistent handles or the device-ID NV index. Never delete or replace the old identity until new artifacts have passed cold-boot, recovery, wrong-device and PCR-mismatch tests.
