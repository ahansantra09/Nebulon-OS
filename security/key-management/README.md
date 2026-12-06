# Nebulon OS Boot Key Management

This directory contains the key-generation and provisioning utilities used by Nebulon's OS-side boot trust chain. It is organized by artifact format and purpose.

## 1. Actual layout

```text
security/key-management/
├── security/
│   ├── common/
│   │   ├── Makefile
│   │   ├── tools/                  shared PEM key-pair writer
│   │   └── host-tools/             generic NKRN/NBDRV sign and verify
│   ├── nbm/
│   │   ├── keys/                   NBM Ed25519 signing pair
│   │   └── tools/                  NBM key generation
│   ├── nbt/
│   │   ├── keys/                   NBT Ed25519 signing pair
│   │   └── tools/
│   ├── ncfg/
│   │   ├── keys/                   NCFG Ed25519 signing pair
│   │   └── tools/
│   ├── nba/
│   │   ├── keys/                   NBA Ed25519 signing pair
│   │   └── tools/
│   ├── nbdrv/
│   │   └── keys/                   NBDRV signing identity
│   └── nkrn/
│       └── keys/                   NKRN signing identity
└── encryption/
    └── nbm/
        ├── keys/                   NBKM encryption-key container
        ├── tools/                  NBKM key generation and parsing
        └── provision-tpm-key.sh    TPM NV provisioning
```

## 2. Signing identities

| Artifact | Private-key location | Runtime trust anchor |
|---|---|---|
| NBM | `security/nbm/keys/signing.priv.pem` | NBM anchor in `security/crypto/verification/src/neb_verify.c` |
| NBT | `security/nbt/keys/signing.priv.pem` | NBT anchor in the same verifier |
| NCFG | `security/ncfg/keys/signing.priv.pem` | NCFG anchor in the same verifier |
| NBA | `security/nba/keys/signing.priv.pem` | NBA anchor in the same verifier |
| NBDRV | `security/nbdrv/keys/signing.priv.pem` | NBDRV anchor used by boot-side payload verification |
| NKRN | `security/nkrn/keys/signing.priv.pem` | NKRN anchor used by boot-side payload verification |

The NBM, NBT, NCFG and NBA anchors are distinct. The current Stage-2 packer uses the NBM Ed25519 signing key; a dedicated Stage-2 identity remains outstanding.

## 3. NBKM encryption key container

The current provisioning script expects a **114-byte NBKM v1 container**, not a raw 32-byte key file.

The container carries:
- NBKM magic and version/algorithm metadata;
- an 8-byte key identifier derived from SHA-256(master key);
- a 32-byte HKDF salt;
- a 32-byte AES-256 master key;
- reserved/tag bytes required by the current container format.

The provisioning script validates the container size and metadata, extracts the salt and master key, checks the key identifier, and writes the 64-byte key+salt payload to TPM NV.

The runtime does not read the NBKM file. It reads the provisioned payload from TPM NV index `0x01800001` under the PCR 7 policy.

## 4. TPM provisioning

Script:

```sh
sudo security/key-management/encryption/nbm/provision-tpm-key.sh \
  security/key-management/encryption/nbm/keys/encryption.key
```

The script:

1. Validates NBKM v1 metadata and exact container size.
2. Extracts the 32-byte salt and 32-byte master key.
3. Verifies the stored key identifier against SHA-256(master key).
4. Captures the current SHA-256 PCR 7 value and creates a PCR policy.
5. Defines TPM NV index `0x01800001` for the 64-byte key+salt payload.
6. Defines and initializes TPM NV counter `0x01800002`.
7. Requires explicit `--replace` for re-provisioning existing indices.

The firmware uses the same PCR 7 policy to release the key and access the rollback counter. Firmware Secure Boot/db changes can change PCR 7 and require controlled re-provisioning.

## 5. Current key-management limitations

- The current NBKM file is a shared development key input, not a per-installation unique key.
- The same encryption master key is currently used by the build-time packaging tools and provisioned into target TPM NV. A TPM does not make a shared key unique.
- Stage-2 currently shares the NBM signing identity.
- Key-version, revocation, overlap and recovery-key procedures are not yet complete.
- The TPM anti-rollback counter is global across the signed artifact set.
- A software vTPM under QEMU validates the protocol flow but is not a physical TPM security boundary.

These are OS-side trust and encryption design issues. Repository/host hardening is not covered here.

## 6. Rules

1. Never embed private signing keys or the AES master key in boot binaries.
2. Keep one signing identity per distinct artifact trust domain.
3. Verify the public anchor used by the bootloader matches the signing identity used by the packager.
4. Never accept plaintext Stage-2 or plaintext NBM as a fallback.
5. Provision the target TPM deliberately and test both normal and recovery paths.
6. Treat key rotation as a coordinated release: update trust anchors, re-sign artifacts, update revocation/version policy and test recovery.
7. Treat any key already distributed with an OS image as exposed to anyone who can extract that image.

