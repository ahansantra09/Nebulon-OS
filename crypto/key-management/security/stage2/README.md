# Stage-2 signing identity (development only)

The dedicated Ed25519 Stage-2 publisher key is generated once by boot CI and
retained temporarily in this private development repository. It is not a
production key. Move it to an offline or HSM-backed release signer and
rotate the embedded STAGE2_TRUSTED_PUBKEY before production. Never use this
identity to sign NBM or any other Nebulon format.
