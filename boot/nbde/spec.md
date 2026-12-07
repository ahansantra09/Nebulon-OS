# NBDE Format and Builder Specification

**Format:** NBDE v1  
**Builder:** `boot/nbde/build/bin/nbde`  
**Source:** `boot/nbde/tools/nbde.c`

## Responsibility

NBDE is the device-bound envelope format. Its builder is independent of NBM and Nebuloader. It accepts an authenticated/encrypted NBEN v2 payload and an NBKM v1 keyfile, wraps the NBKM key to the target device's RSA-3072 TPM public key using RSA-OAEP-SHA256, and emits one NBDE v1 container.

NBDE does not sign artifacts, encrypt NBEN payloads, or build NBM modules. Those operations remain with their owning format tools.

## Universal tool

One executable: `nbde`.

```sh
make -C boot/nbde all
make -C boot/nbde list
nbde build --payload-nben payload.nben --keyfile artifact.nbkm --artifact-type nbm|efi --device-public-key tpm-public.pem --output artifact.nbde
```

The builder validates NBKM v1 structure and key ID, validates NBEN v2 header and artifact type, requires a 3072-bit RSA public key, computes the device ID from DER SubjectPublicKeyInfo, and wraps the complete 114-byte NBKM file using OAEP-SHA256. Output is written to a temporary file beside the destination, flushed and synced, then atomically renamed.

## Binary layout

| Offset | Size | Field |
|---:|---:|---|
| 0 | 64 | NBDE v1 header |
| 64 | 384 | RSA-3072 OAEP-SHA256 wrapped NBKM v1 keyfile |
| 448 | variable | NBEN v2 authenticated ciphertext payload |

Header fields are little-endian: version=1, algorithm=1, artifact type (1=NBM, 2=EFI), header size=64, wrapped-key size=384, and 64-bit payload size. The 16-byte device ID is the first 16 bytes of SHA-256 over DER SubjectPublicKeyInfo.

## Validation

The boot workflow tests OAEP unwrap, NBEN decrypt round-trip, wrong-key rejection, and independent TPM device identities for both NBM and EFI payloads.
