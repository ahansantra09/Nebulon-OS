# Boot Key Management

Key material and key-generation code for the boot chain, organised by
**file format** — not by tool, not by individual file.

## What lives here

```
boot/key-management/
├── security/
│   ├── common/tools/  pem.c/h            (shared PEM pair writer)
│   ├── nbm/
│   │   ├── keys/    signing.priv.pem (0600), signing.pub.pem
│   │   └── tools/   keygen.c/h          (linked into nbm-sign)
│   ├── nbt/
│   │   ├── keys/    signing.priv.pem (0600), signing.pub.pem
│   │   └── tools/   keygen.c/h          (linked into nbt-sign)
│   ├── ncfg/
│   │   ├── keys/    signing.priv.pem (0600), signing.pub.pem
│   │   └── tools/   keygen.c/h          (linked into ncfg-sign)
│   └── nba/
│       ├── keys/    signing.priv.pem (0600), signing.pub.pem
│       └── tools/   keygen.c/h          (linked into nba-sign)
└── encryption/nbm/
    ├── keys/    encryption.key
    └── tools/   keygen.c/h, nbkm_keyfile.c/h   (linked into nbm-encrypt)
```

- `security/nbm/keys/` — the one Ed25519 pair every `.nbm` in the
  system is signed with. The public half must equal the bootloader's
  embedded `TRUSTED_PUBKEY` (`boot/nbm/security/src/neb_verify.c`);
  `make -C boot/nbm test` asserts this on every run.
- `security/nbt/keys/` — the one Ed25519 pair every `.nbt` boot table
  is signed with. The public half must equal the bootloader's
  embedded `NBT_TRUSTED_PUBKEY` (same file);
  `make -C boot/nbt test` asserts this on every run.
- `security/ncfg/keys/` — the one Ed25519 pair every `.ncfg`
  configuration is signed with (sign-only — NCFG has no encryption).
  The public half must equal the bootloader's embedded
  `NCFG_TRUSTED_PUBKEY` (same file);
  `make -C boot/ncfg test` asserts this on every run.
- `security/nba/keys/` — the one Ed25519 pair every `.nba` boot
  animation is signed with (sign-only — NBA has no encryption).
  The public half must equal the bootloader's embedded
  `NBA_TRUSTED_PUBKEY` (same file);
  `make -C boot/nba test` asserts this on every run.
- `security/common/tools/` — the format-agnostic PEM pair writer
  shared by every per-format keygen. Compiled as a bare object into
  `nbm-sign`, `nbt-sign`, `ncfg-sign` and `nba-sign` by their
  Makefiles.
- `encryption/nbm/keys/` — the one AES-256 master key every `.nbm`
  is encrypted with. Mirrored into
  `boot/nbm/encryption/include/nbkm_key.h` for the loader's decrypt
  path. **NBT, NCFG and NBA have no encryption.**

## Rules

1. **One key per format, one folder per format.** Formats never
   share keys: a `.nbm` key cannot sign a `.nbt` and vice versa (the
   boot anchors are separate, and the master tests assert both);
   `.ncfg` and `.nba` behave the same with their own anchors. New
   formats get their own sibling folders the same way; `nbm`, `nbt`,
   `ncfg` and `nba` exist today.
2. **Nothing sensitive in the build.** The tools' `-keygen` modes
   link the keygen objects; `boot/nbm/tools/`, `boot/nbt/tools/`,
   `boot/ncfg/tools/` and `boot/nba/tools/` themselves contain
   neither keys nor key-generation code.
3. **No stray keys.** Key material does not sit anywhere else —
   never in `boot/nbm/build/`, never at the repo root. Everything is
   under this directory. `make -C boot/nebuloader scan-keys` runs
   `tools/scan_private_key.sh` over build artifacts on every build
   and fails if a private key shows up.

## Keys

| Key | Files | Used by |
|-----|-------|---------|
| `.nbm` signing pair | `security/nbm/keys/signing.{priv,pub}.pem` | `nbm-sign`, loader verify |
| `.nbt` signing pair | `security/nbt/keys/signing.{priv,pub}.pem` | `nbt-sign`, loader verify |
| `.ncfg` signing pair | `security/ncfg/keys/signing.{priv,pub}.pem` | `ncfg-sign`, loader verify |
| `.nba` signing pair | `security/nba/keys/signing.{priv,pub}.pem` | `nba-sign`, loader verify |
| `.nbm` master key | `encryption/nbm/keys/encryption.key` | `nbm-encrypt` / loader decrypt |
