# NBDE v1 — Device-bound boot-artifact envelope

Status: direct per-artifact DEK implementation is in the host packager, TPM provisioning utility, transferer and NBM loader. CI/QEMU acceptance is being re-established after the direct-DEK migration. Physical TPM validation and production key rotation remain outstanding.

## Purpose
NBDE is an outer device-binding envelope for a complete NBEN v2 encrypted boot artifact. NBEN provides AES-256-GCM payload confidentiality and integrity; NBDE protects the per-artifact NBKM v1 data-encryption key for one TPM identity.

Supported artifact types:
- 1 — NBM module (.nbm).
- 2 — Stage-2 EFI image (nebuloader.efi).

Each installation receives a distinct RSA-3072 decrypt-only wrapping key generated inside its TPM. The private key is non-exportable. Only the public PEM and 16-byte device key ID are exported.

## Cryptographic construction
- Payload encryption: NBEN v2 AES-256-GCM with one random 256-bit DEK per artifact.
- Wrapped secret: complete 114-byte NBKM v1 key record containing the artifact DEK. The DEK is wrapped once per device; ciphertext is identical across devices.
- Key wrapping: RSA-3072 OAEP with SHA-256 and MGF1-SHA-256.
- Device key ID: first 16 bytes of SHA-256 over DER SubjectPublicKeyInfo.
- Each artifact gets a fresh random 256-bit DEK at package creation. Stage-2, normal NBM and recovery NBM each have distinct DEKs. The NBEN ciphertext is generated once and remains identical across devices; each installation receives a different NBDE RSA-OAEP wrapper for the same DEK.
- The TPM RSA decrypt object is authorized by the device's SHA-256 PCR 7 policy. The 16-byte device-ID NV index is public-readable metadata; the non-exportable RSA private key remains the authoritative per-device binding.

The private RSA key must never be exported or copied into an image, repository, CI artifact, or host filesystem.

## Distribution and per-device enrollment
The common NBEN ciphertext is created once with the artifact's random DEK and can be distributed unchanged. A trusted installer/enrollment service obtains that same DEK from the protected release workspace, reads the target device's TPM public key, and creates that device's NBDE wrapper. It repeats the wrapping operation for each installation; the NBEN payload bytes do not change, while the NBDE device ID and RSA-OAEP ciphertext do.

The plaintext NBKM DEK record is a build/enrollment secret, not a distributable file. It must never be copied to the EFI System Partition, placed in the common public artifact bundle, or committed to source control. The installer must receive it through an authenticated, access-controlled provisioning channel or protected offline release workspace, then erase its working copy after producing the device wrapper. This design deliberately adds no second publisher-encryption layer. If an installation channel cannot protect delivery of the DEK to the trusted installer, per-device wrapping cannot be performed securely without introducing a separate key-transport mechanism.

## NBEN v2 DEK and authenticated data
The NBKM v1 key record contains the 32-byte random DEK. The host encryptor and boot decryptor use those exact 32 bytes directly as the AES-256-GCM key; no HKDF fan-out or shared master key is used. The 32-byte salt field is reserved compatibility space and is not used in DEK mode. The complete 64-byte NBEN header is passed as AES-GCM additional authenticated data. The header fields, 12-byte nonce, sizes, file type, flags, key ID and reserved bytes are therefore authenticated with the ciphertext. The GCM tag is 16 bytes.

Boot-side AES-GCM is decrypt-only and uses a stack-owned context; it performs no heap allocation. It authenticates the ciphertext and tag before writing plaintext. Failed authentication clears the output range and fails closed. NBEN validation rejects truncated/trailing payloads and payloads above the 64 MiB boot limit.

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
The \`provision-device-wrapping-key.sh\` utility:
1. Creates a TPM-resident RSA-3072 storage parent and decrypt-only child.
2. Binds the child's authPolicy to the current SHA-256 PCR 7 state.
3. Persists the child at handle \`0x81010002\`; private material never leaves the TPM.
4. Exports the public PEM and computes the 16-byte device key ID.
5. Stores that ID at NV index \`0x01800007\` with the same PCR 7 policy for reads.

At boot, \`NebTpmUnwrapDeviceKey\` reads the public device ID, rejects a mismatched package ID, then applies PCR 7 policy to the non-exportable RSA object at \`0x81010002\` for OAEP-SHA256 unwrap. Anti-rollback counters are public-readable; PCR 7 policy remains mandatory for monotonic increments. The NBKM DEK record is returned only after the TPM command succeeds.

The transferer accepts NBDE type 2 for Stage-2; the NBM loader accepts type 1 for NBM. Plain NBEN and plaintext artifacts are rejected. NBEN header validation and GCM authentication are mandatory after unwrapping; signature and structural checks remain mandatory before execution.

The former shared-key/NV-index \`0x01800001\` design is a legacy development path only. It is not read by the active NBDE boot path and must not be documented as the current provisioning mechanism.

## Validation requirements
Reject unknown versions, algorithms or artifact types; non-zero reserved bytes; incorrect header size; wrong wrapped-secret size; integer overflow; truncation; trailing bytes; and a device ID mismatch. Validate NBKM structure and key ID, NBEN header, DEK identifier and GCM tag, then artifact signature and structure before execution. The outer header is untrusted metadata, not an authenticity proof.

## Compatibility and rollout
- NBEN v2 and the 114-byte NBKM v1 container layout remain unchanged; NBKM's 32-byte secret is interpreted as the per-artifact DEK, and the legacy HKDF interpretation is not accepted by this build.
- NBDE v1 is required for current boot artifacts.
- Current transferer and NBM loader reject legacy NBEN-only and plaintext fallback paths.
- The old shared \`encryption.key\` is not consumed by the current NBDE boot path and must not be used for production.
- CI QEMU/swtpm tests exercise device-unique provisioning, Stage-2 NBDE, normal/recovery NBM NBDE and full boot handoff.
- Physical TPM validation, authenticated key rotation/revocation and production key custody remain release gates.

## Rotation
A reinstall or TPM replacement is a new device identity and requires newly packaged artifacts. Rotation requires an authenticated migration/recovery procedure. Provisioning refuses to overwrite existing persistent handles or the device-ID NV index. Do not retire the old identity until new artifacts pass cold-boot, recovery, wrong-device and PCR-mismatch tests.
