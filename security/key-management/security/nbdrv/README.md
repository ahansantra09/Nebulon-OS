# NBDRV signing key

- Algorithm: Ed25519
- Key generation: version 1
- Trust anchor: embedded in `security/crypto/verification/src/neb_verify.c`
- Purpose: authenticate every NBDRV driver payload before it is handed to NKRN.

The private key is temporarily stored in this private repository at the user's
explicit direction. Move it to offline or hardware-backed signing storage
before production distribution. Never place it in the ESP or a boot binary.
