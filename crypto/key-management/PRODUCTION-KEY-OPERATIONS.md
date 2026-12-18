# Production key custody, rotation and revocation

## Security boundary

This document defines production key custody and operating procedures. It does not claim the current repository has completed the migration. The former development private signing keys have been removed from the current main working tree, their embedded public trust anchors are disabled placeholders, and the keys remain recoverable from Git history and prior clones. Treat them as compromised and do not promote them to production.

**Never put production private keys in Git, GitHub Actions artifacts, release archives, EFI/NXFS images, or ordinary CI variables.** A private repository is not a key vault. Removing a key from the current tree does not remove historical Git objects or existing clones.

## Key hierarchy

| Identity | Private-key custody | Purpose | Rotation unit |
|---|---|---|---|
| Nebulon offline root | Offline HSM, with a separately stored tested backup HSM | Signs subordinate key certificates and trust metadata only | Rare, planned root ceremony |
| Stage-2 signer | HSM-backed signing service, separate key object and access policy | Signs Nebuloader Stage-2 detached Ed25519 signatures | Stage-2 identity |
| NBM signer | Separate HSM-backed signing identity | Signs NBM packages | NBM identity |
| NBT / NCFG / NBA signers | Separate HSM key objects or distinct signing-service identities | Sign their respective formats only | Per-format identity |
| UEFI Secure Boot signer | Offline or controlled HSM-backed Authenticode signing system | Signs BOOTX64.EFI | Firmware certificate |
| Device wrapping key | Generated inside each device TPM 2.0; private object never exported | Unwraps that device's package DEK | Per device |
| Recovery authority | Separate offline HSM key, dual-control operation | Authorises recovery metadata and replacement trust policy | Recovery authority |

The root key is not a daily build key. It authorises subordinate public keys and their roles. The Stage-2 signer must not be accepted as an NBM signer, and the NBM signer must not be accepted as a Stage-2 signer. The verifier must enforce artifact role as well as key ID and key generation.

## Storage choices

### Preferred production arrangement

- Use a production HSM (on-premises network HSM or managed cloud HSM/KMS with asymmetric signing support) for the offline root and release signing identities.
- Keep the root key offline. Use dual control / quorum approval for root operations and backups.
- Keep online Stage-2 and NBM signing identities in distinct HSM key objects with least-privilege signing policies. Build workers submit digest/sign requests; they never receive private key bytes.
- Keep public certificates, public keys, key IDs, role assignments, validity windows and revocation metadata in the source repository. Public material is not secret.
- Generate per-device wrapping keys inside the TPM during installation. Store only the TPM public key and opaque key identifier in the provisioning record. Do not centralise device private keys.
- Keep recovery credentials separate from ordinary release signing. Test recovery media and procedures before production rollout.

A managed signing service is acceptable only if it provides non-exportable asymmetric keys, audit logs, role separation, revocation/disable controls, strong operator authentication and a documented backup/recovery story. A generic secret store containing exportable PEM files is a temporary development bridge, not the preferred production signing boundary.

### Development and CI

- QEMU/OVMF/swtpm CI generates throwaway role-separated Ed25519 identities and a throwaway UEFI Authenticode certificate per run. They must never be trusted by production devices.
- For production releases, use a protected release workflow that requests signatures from the HSM service. Never check out or inject a production private PEM into a general-purpose CI runner.
- If temporary secret-based integration is unavoidable, use a dedicated environment with required reviewers, short-lived credentials, restricted workflow permissions and no secret values in artifacts/logs. Prefer a remote signing API over a PEM secret.
- Do not store production encryption DEKs as GitHub secrets. Generate a DEK per installation/package and wrap it to that installation's TPM public key.

## Rotation model

Every signed artifact must carry a key ID, key generation, artifact role and security version. The boot trust store must support a controlled overlap of old and new public identities.

1. Generate the replacement key inside its HSM; export only its public key.
2. Add the new public key and role binding to verifier/trust metadata while retaining the old key temporarily.
3. Build and sign a test release with the new identity. Confirm Stage-2 rejects NBM signatures and NBM rejects Stage-2 signatures.
4. Re-sign all applicable release artifacts and package them with fresh per-device DEKs/envelopes.
5. Test clean boot, upgrade, recovery boot, interrupted update, wrong-key rejection, rollback rejection and cold reboot on QEMU/swtpm.
6. Validate the same process on representative physical TPM hardware and production Secure Boot firmware.
7. Deploy new trust metadata and artifacts. Confirm fleet adoption/health before disabling the old signer.
8. Disable the old HSM key for signing, publish its revocation state, and remove its public trust anchor only when the minimum supported installed base can understand the replacement/revocation policy.
9. Retain an auditable record of key ID, generation, activation, retirement, approvers and affected release hashes. Never retain retired private keys as a convenient fallback.

Do not rotate a root key and subordinate signing keys in one untested step. Root rotation requires a cross-signing or other explicit trust-transition mechanism that old installed bootloaders can validate.

## Revocation model and offline limitation

Revocation is not instantaneous on a machine that never contacts a service. An offline bootloader cannot learn that a signer was compromised after its trust metadata was installed.

Nebulon therefore needs a signed, versioned revocation policy distributed through authenticated OS updates/recovery media, plus a TPM-backed monotonic trust-policy version (or equivalent anti-rollback state). The boot chain must reject:
- a revoked key ID even if its signature is mathematically valid;
- a trust policy older than the TPM-stored policy version;
- an artifact security version below the TPM-stored minimum;
- an artifact signed for a different role.

For devices that remain offline, revocation takes effect when they receive the updated trust policy. Emergency recovery media must carry a newer authenticated policy. Do not promise immediate remote revocation for an offline PC.

The current implementation has separate TPM NV monotonic counters for Stage-2, NBM, NBT, NCFG and NBA security versions. These counters prevent rollback of each artifact family's version, but they are not a per-role key-revocation database: they do not identify revoked key IDs, express signer-role transitions, or distribute an authenticated revocation policy. The trust-policy format, update protocol and recovery behavior must be implemented and tested before claiming production revocation support.

## Incident response checklist

1. Identify the compromised key ID, role, generation and affected artifact hashes.
2. Disable the key in the HSM signing policy immediately.
3. Generate a replacement identity in the same role; do not reuse the compromised key.
4. Publish a signed revocation/trust-policy update with a higher policy version.
5. Re-sign and re-encrypt affected artifacts; provision new device envelopes where required.
6. Deliver the update through normal update channels and signed recovery media.
7. Verify rejection of old-key artifacts, rollback resistance, and recovery on QEMU/swtpm and physical devices.
8. Preserve audit evidence; do not publish private-key material or sensitive HSM backup details.

## Current Nebulon migration status

- Stage-2 and NBM use separate signing identities and role-specific verification anchors.
- NBDE v1 wraps NBEN v2 payloads for both Stage-2 (artifact type 2) and NBM (artifact type 1).
- Each boot artifact receives a fresh NBKM key file. The device TPM holds a unique RSA-3072 decrypt-only private object at handle 0x81010002; only its public key is exported.
- The device key ID is stored in PCR 7-protected TPM NV index 0x01800007. The TPM RSA object itself also requires the PCR 7 policy.
- The current transferer and NBM loader reject NBEN-only and plaintext artifacts. The former role-specific private PEMs have been removed from the current tree; their Git-history copies remain compromised. The old shared NBKM development key file remains as a legacy artifact and is not consumed by the current boot path.
- TPM NV indices 0x01800002 through 0x01800006 hold per-artifact rollback counters. Indices 0x01800008 and 0x01800009 hold monotonic boot-attempt and boot-success counters; NCFG Boot.fail is only a mutable mirror.
- QEMU/swtpm has exercised Stage-2 NBDE, normal NBM NBDE, recovery NBM NBDE, and TPM-authoritative recovery. This does not validate physical TPM provisioning, production HSM custody, or fleet revocation.
- Device wrapping-key rotation is not yet an automated dual-slot migration. The current provisioner refuses to overwrite existing persistent handles or the device-ID NV index; production rotation needs an authenticated overlap/recovery ceremony and a tested repackaging rollout.

These items remain production gates. Do not claim production key rotation or revoke consumer trust until persistent replacement trust metadata, physical TPM validation, rollback behavior, key rotation and recovery have passed the migration gates in BOOT-KEY-MIGRATION.md. The former private PEMs are absent from the current tree but their historical copies must still be treated as compromised.
