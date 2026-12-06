# NKRN signing key

- Algorithm: Ed25519
- Key generation: version 1
- Trust anchor: embedded in `security/crypto/verification/src/neb_verify.c`
- Purpose: authenticate the NKRN kernel image before it is mapped or executed.

The private key is temporarily stored in this private repository at the user's
explicit direction. Move it to offline or hardware-backed signing storage
before production distribution. Never place it in the ESP or a boot binary.
