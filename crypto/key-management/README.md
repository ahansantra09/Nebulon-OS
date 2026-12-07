# Nebulon OS Central Key Management

This is the single key-management home for the entire OS. All keys, including every boot-chain key, are stored or provisioned from `crypto/key-management/`. No other root-level key-management directory is permitted.

## Layout

- `security/common/`: shared PEM writer and generic host signing support.
- `security/stage2/keys/`: dedicated Stage-2 Nebuloader signing identity.
- `security/nbm/keys/`: NBM signing identity.
- `security/nbt/keys/`: NBT signing identity.
- `security/ncfg/keys/`: NCFG signing identity.
- `security/nba/keys/`: NBA signing identity.
- `security/nbdrv/keys/`: NBDRV signing identity.
- `security/nkrn/keys/`: NKRN signing identity.
- `encryption/nbm/keys/`: NBKM development encryption-key container.
- `security/*/tools/` and `encryption/nbm/tools/`: key-generation and key-file handling sources.
- `encryption/nbm/provision-*.sh`: TPM device-wrapping-key and rollback-counter provisioning.

All paths above are relative to `crypto/key-management/`.

## Signing trust domains

| Artifact | Private key | Public trust anchor |
|---|---|---|
| Stage-2 | `security/stage2/keys/signing.priv.pem` | Embedded Stage-2 anchor in `boot/crypto/verification/src/neb_verify.c` |
| NBM | `security/nbm/keys/signing.priv.pem` | NBM anchor in the same verifier |
| NBT | `security/nbt/keys/signing.priv.pem` | NBT anchor in the same verifier |
| NCFG | `security/ncfg/keys/signing.priv.pem` | NCFG anchor in the same verifier |
| NBA | `security/nba/keys/signing.priv.pem` | NBA anchor in the same verifier |
| NBDRV | `security/nbdrv/keys/signing.priv.pem` | NBDRV anchor used by boot-side payload verification |
| NKRN | `security/nkrn/keys/signing.priv.pem` | NKRN anchor used by boot-side payload verification |

Each artifact trust domain has a distinct signing identity. Stage-2 must never be verified with the NBM key.

## Encryption and device provisioning

The NBKM v1 container is used by host packaging/provisioning tools. The current boot path wraps per-artifact NBKM key material to the target TPM's RSA-3072 OAEP-SHA256 device key, then decrypts NBEN v2 AES-256-GCM payloads after TPM unwrap. The runtime does not load a repository key file; it obtains authorized key material through the TPM-bound flow.

Provision the device wrapping key with:

```sh
bash crypto/key-management/encryption/nbm/provision-device-wrapping-key.sh <output-directory>
```

Provision rollback counters with:

```sh
bash crypto/key-management/encryption/nbm/provision-rollback-counters.sh
```

The legacy shared `encryption.key` is development-era material and is not a production device key. Do not use it as a universal production secret.

## Build and CI integration

Format-specific universal executables remain in their owning folders. Their Makefiles consume the signing/key-generation assets from this directory; the tools themselves are not moved here. The boot workflow uses the same central paths for signing, packaging, TPM provisioning and recovery tests.

## Security requirements

- Never embed private signing keys or AES master keys in EFI/NBM/runtime binaries.
- Never treat a private GitHub repository as a production key vault.
- Never put production private keys in Git, CI artifacts, release archives or ordinary CI variables.
- Replace checked-in development keys through a controlled key ceremony before release. Because old Git commits and clones may retain existing material, replacing a key also requires revocation/rotation—not merely deleting the current file.
- Keep one signing identity per trust domain and verify that the boot trust anchor matches the corresponding packager identity.
- Test normal boot, recovery boot, wrong-device rejection, tamper rejection and rollback behavior after every key rotation.
- CI `swtpm` testing is not physical TPM validation.

See `BOOT-KEY-MIGRATION.md`, `PRODUCTION-KEY-OPERATIONS.md` and `encryption/nbm/NBDE-v1-SPEC.md` for detailed procedures and formats.
