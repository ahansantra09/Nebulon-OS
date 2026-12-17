# Nebulon boot build standard

## Module target contract

Each format module owns its deployment script. A module deploy script may build,
sign, verify, package and stage only that module's format under the shared EFI
staging root. It must not write the disk image.

- `boot/nbt/deploy.sh`: imports `nebulon.xml` against the selected image,
  derives the NXFS partition GUID, signs/verifies NBT and stages
  `EFI/NEBULON/nebulon.nbt`.
- `boot/nbm/deploy.sh`: signs and verifies NBM sources, encrypts/packages
  deployment copies and stages `manifest/{GUID}.nbm` plus
  `manifest/Recovery.nbm`.
- `boot/ncfg/deploy.sh`: converts the existing input-only `boot.ini`,
  signs/verifies the result and stages `Configuration/{GUID}.ncfg`.
- `boot/nba/deploy.sh`: generates, signs/verifies and stages the splash as
  `EFI/NEBULON/display`.

The braces in `{GUID}` are literal filename characters. The normal OS NBT
entry ID, normal NBM filename and NCFG filename all use the same NXFS
partition GUID. Recovery retains `Recovery.nbm` and its NBT entry ID remains
blank/zero until recovery identity is designed.

## Top-level orchestration

`boot/deploy.sh` is intentionally thin. It builds the modules, invokes their
deployment scripts in dependency order (NBT before NBM and NCFG), then calls
`make -C vm deploy IMAGE=...` once to write the assembled EFI staging tree
and system payloads to the selected image. It contains no format-specific
signing, encryption, conversion, filename or staging logic.

All module scripts accept the shared `IMAGE` and `EFI_STAGE` environment
variables. The NBT importer uses `NEBULON_IMAGE` to select the target disk.
The deployment scripts stage files only; `vm/Makefile deploy` performs the
actual image write.

## Source/artifact locations

- `boot/nbm/files/`: NBM module sources and generated NBM payloads.
- `boot/nbt/files/`: editable XML source and generated NBT.
- `boot/ncfg/files/`: existing editable `boot.ini` and generated config.
  The deployment flow never creates or overwrites `boot.ini`.
- `boot/nba/files/`: generated splash NBA.

## Security operations

Signing and encryption preserve the source extension. NBM encryption and
device-key packaging occur on temporary deployment copies; the original NBM
source remains signed but unencrypted. Private signing keys remain outside
the EFI image. The device wrapping public key is supplied through
`DEVICE_PUBLIC_KEY`.

## Validation

Deployment scripts have not been executed as part of this source change.
