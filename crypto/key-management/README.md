# Nebulon OS — Central Key Management

**One home for every Nebulon key:** `crypto/key-management/`. This includes boot-chain signing identities, format signing identities, encryption key-generation sources, NBKM key handling and TPM provisioning. No key-management subsystem is to be created under `boot/`.

## 1. Directory ownership

```text
crypto/key-management/
├── security/
│   ├── common/tools/                 Shared PEM/key helper source
│   ├── stage2/keys/                  Nebuloader Stage-2 signing identity
│   ├── nbm/keys/                     NBM signing identity
│   ├── nbt/keys/                     NBT signing identity
│   ├── ncfg/keys/                    NCFG signing identity
│   ├── nba/keys/                     NBA signing identity
│   ├── nbdrv/keys/                   NBDRV signing identity
│   └── nkrn/keys/                    NKRN signing identity
└── encryption/
    └── nbm/
        ├── tools/                    NBKM creation and parsing
        ├── keys/                     Legacy development key material
        ├── provision-device-wrapping-key.sh
        └── provision-rollback-counters.sh
```

The per-format directories own identities, not separate crypto implementations. Generic signing primitives live under `crypto/security/`; shared AES/GCM/HKDF and NBDE format code live under `crypto/encryption/`. Format tools stay in their owning format directories and link shared libraries; they do not duplicate shared crypto code.

## 2. Signing keys: publisher identity

Signing proves that an artifact was produced by a trusted Nebulon release identity and has not been modified since signing. It does **not** encrypt the artifact.

Each trust domain has a distinct Ed25519 identity:

| Key directory | Signs | Why separate |
|---|---|---|
| `security/stage2/keys/` | `nebuloader.efi` Stage-2 | A Stage-2 signer must not be accepted as an NBM signer |
| `security/nbm/keys/` | `.nbm` modules | NBM publisher authority is independent |
| `security/nbt/keys/` | `.nbt` boot table | Prevents a module signer changing boot selection |
| `security/ncfg/keys/` | `.ncfg` configuration | Configuration authority is independent |
| `security/nba/keys/` | `.nba` boot animation | Animation assets cannot gain boot-code authority |
| `security/nbdrv/keys/` | `.nbdrv` drivers | Driver trust is separate |
| `security/nkrn/keys/` | `.nkrn` kernel payload | Kernel trust is separate |

The private signing key stays on the packaging/signing side. The corresponding public trust anchor is compiled into or provisioned to the verifier for that artifact role. A verifier must select the trust anchor by artifact type/role; it must never try a convenient different key if verification fails.

The current development tree contains private PEM files for several of these identities. That is convenient for automated development builds but **not production-safe**. A private GitHub repository is not a key vault. Removing a PEM from the latest commit does not erase old Git history, clones, caches or artifacts. Before production, generate replacement identities in an offline HSM or controlled signing service, update public trust anchors, re-sign artifacts and revoke the development identities.

UEFI firmware's Authenticode/Secure Boot certificate is a separate trust system. The Nebulon Ed25519 Stage-2 signature does not replace firmware Secure Boot authentication of `BOOTX64.EFI`.

## 3. NBKM: what the key file contains

**NBKM means Nebulon Key Material.** It is a binary key-material container used by host packaging tools and the device-bound boot flow. It is not an executable, not an NBM module, and not an encrypted payload.

NBKM v1 is 114 bytes and contains:
- a 4-byte `NBKM` magic;
- version and algorithm identifiers;
- key-size metadata;
- a 32-byte random AES master key;
- a 32-byte random salt;
- an 8-byte key identifier derived from SHA-256 of the master key;
- reserved/tag fields required by the v1 layout.

The master key and salt are secret. The key ID is an identifier, not a secret. The current keyfile-generation code is `encryption/nbm/tools/nbkm_keyfile.c`; the universal `nbm encrypt -keygen` command calls this functionality. It creates a fresh random master key and salt and writes the NBKM file with restrictive host permissions.

The checked-in `encryption/nbm/keys/encryption.key` is legacy development material. It must not be treated as the production key for every NBM. Current device-bound packaging generates a fresh NBKM key file for each artifact (normal NBM, recovery NBM and Stage-2 each get different key material).

## 4. How encryption, packaging and TPM fit together

These are three different layers:

1. **NBKM — key material.** Contains the per-artifact AES master key and salt.
2. **NBEN v2 — encrypted payload representation.** AES-256-GCM encrypts the complete signed artifact. HKDF-SHA256 derives a per-file AES key from the NBKM master key/salt and artifact context. The 64-byte NBEN header is authenticated as GCM additional authenticated data. The 16-byte GCM tag detects tampering.
3. **NBDE v1 — device-bound outer envelope.** Contains a 64-byte header, a 384-byte RSA-3072 OAEP-SHA256-wrapped complete 114-byte NBKM key file, and the NBEN payload. Its artifact-type field separates NBM from EFI Stage-2. Its device ID binds the package to one TPM public key.

The packager uses the target device's exported RSA public key. The matching RSA private key is generated inside that device's TPM 2.0 and is non-exportable. The TPM key is decrypt-only; it unwraps NBKM. The device key ID is also stored in TPM NV index `0x01800007`. The TPM RSA object and ID read are protected by a SHA-256 PCR 7 policy.

At boot:
- Stage-1 transferer accepts only NBDE type 2 (EFI Stage-2).
- Stage-2 NBM loader accepts only NBDE type 1 (NBM).
- The TPM checks its PCR 7 policy and device ID, then unwraps NBKM.
- Boot code validates NBEN, authenticates/decrypts AES-GCM, verifies the artifact's Ed25519 signature and enforces the TPM rollback version before executing/loading it.
- Plaintext and NBEN-only fallback paths are rejected by the current device-bound boot path.

A valid NBDE header alone does not prove authenticity. RSA wrapping only makes the NBKM material available to the matching device; GCM authenticates ciphertext; the Ed25519 signature authenticates the publisher. These checks are complementary.

## 5. Filename invariant

Encryption changes file contents, **never the artifact's filename or extension**:
- encrypted NBM remains `<name>.nbm`;
- encrypted Stage-2 remains `nebuloader.efi`.

NBEN and NBDE are identified by their binary magic/header, not by suffixes such as `.enc`, `.dec`, `.nben` or `.nbde`. Intermediate files used by CI also retain the artifact's native extension. The key file is still named `.nbkm` because it is a key-material file, not the encrypted artifact.

## 6. Device provisioning

`encryption/nbm/provision-device-wrapping-key.sh` creates the TPM-resident RSA-3072 decrypt-only key, applies the PCR 7 policy, persists the key at handle `0x81010002`, exports only the public key, computes the device ID and stores that ID in the policy-protected NV index.

`encryption/nbm/provision-rollback-counters.sh` provisions monotonic TPM NV counters for artifact security versions and boot-attempt/success accounting. Those counters protect against rollback; they are not signing keys and do not encrypt files.

A new TPM or reinstall means a new device identity: generate new per-artifact NBKM material, wrap it to the new TPM public key and deploy the matching NBDE packages. Never copy the TPM private key to another device.

## 7. Production custody and rotation

- Root/recovery signing authority: offline HSM with controlled backup and dual approval.
- Stage-2, NBM and other release signers: separate HSM key objects or isolated signing identities with audit logs.
- Device wrapping private key: generated and retained inside each TPM; never exported.
- Per-artifact NBKM: generated for packaging, wrapped to the device public key; do not commit or publish the plaintext key file.
- Public keys, key IDs, role bindings, key generations and signed revocation metadata may be stored in the repository.
- Rotate by adding the replacement public trust anchor, testing cross-role rejection, re-signing/repackaging, validating recovery and rollback, then revoking the old identity. Offline devices learn revocation only after receiving an authenticated updated policy.

See `BOOT-KEY-MIGRATION.md`, `PRODUCTION-KEY-OPERATIONS.md` and `encryption/nbm/NBDE-v1-SPEC.md` for implementation and release gates.

## 8. What is and is not production-complete

Implemented and exercised in QEMU/swtpm: per-artifact NBKM generation in the test flow, RSA-OAEP device binding, NBDE packaging, NBEN authenticated encryption, Stage-2 and NBM role separation, normal/recovery boot and TPM rollback counters.

Still outstanding: remove/rotate checked-in development private keys through a controlled ceremony; production HSM integration; physical TPM and firmware Secure Boot validation; authenticated key revocation/trust-policy distribution; and full negative testing for PCR mismatch and interrupted provisioning. A green CI run with swtpm is not physical hardware certification.
