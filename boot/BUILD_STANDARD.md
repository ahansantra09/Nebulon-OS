# Nebulon boot build standard

This standard applies to the active boot modules: NBM, NBT, NCFG, NBA,
Nebuloader, and boot crypto. The vendored GNU-EFI tree and frozen
boot/.nba reference tree are not rewritten by this standard.

## Module target contract

- all: normal unsigned build outputs; no tests, signing, encryption, packaging,
  disk modification, or deployment.
- dirs: create build directories.
- libs: build the module's static libraries and required shared crypto archives.
- tools: build the module's one format-specific host executable and atomically
  publish it as ROOT/tools/<format>. Existing format-specific executables in
  ROOT/tools are removed only after the replacement executable is ready.
- files: generate the module's normal file artifacts.
- test: build the test runner under ROOT/tests and run it. Test scratch data
  belongs under /tmp and is removed on exit.
- sign: sign exactly INPUT, in place, with no output suffix.
- encrypt: NBM only; encrypt exactly INPUT in place, retaining its .nbm name.
- verify: verify exactly INPUT and print YES or NO. No directory discovery.
- clean: remove only that module's build directory.
- list/help: describe the supported targets.

No module Makefile exposes install, deploy, or rebuild. Deployment is
orchestrated by boot/deploy.sh, which invokes Makefiles and the published
format tools, then delegates disk deployment to vm/Makefile.

## Source and artifact locations

The module `files/` directories are the persistent source-of-truth locations:

- `boot/nbm/files/`: NBM module C/assembly sources and the generated `.nbm`
  payloads. Intermediate objects and ELF files stay under `build/`.
- `boot/ncfg/files/`: editable `boot.ini` and generated `boot.ncfg`.
- `boot/nbt/files/`: editable `nebulon.xml` source and generated `nebulon.nbt`.
  `make -C boot/nbt files` imports XML through the existing `nbt` executable.
  The `{GUID}` path token is expanded from the selected GPT partition GUID;
  deployment sets `NEBULON_IMAGE` to the selected target image; the importer reads SYSTEM partition 2 from that image. The NBM path token expands to a braced GUID (`{GUID}.nbm`). The recovery entry intentionally has no partition/GUID ID yet.

`make clean` removes only build outputs and must preserve everything in
these `files/` directories. NBT uses XML as its editable source. The existing single `nbt` executable
imports `nebulon.xml` into `nebulon.nbt`; no extra file format or executable
is introduced. NCFG's existing `boot.ini` is input-only: the build converts
it into `boot.ncfg` and never creates or overwrites the INI source.

## One executable per format

The executable names are nbm, nbt, ncfg, nba, and nebuloader. Subcommands
provide create/build, inspect/view/edit, sign, verify, encrypt, decrypt,
and package operations as appropriate. The source implementation may remain
split into internal command modules; those are linked into one executable,
not published as separate tools.

## In-place security operations

Signing and encryption preserve the input path and extension. The operation
uses the format tool's in-place mode and preserves the original path and
extension. The Make targets pass exactly one explicit INPUT and never invoke
batch/directory modes. The current shared host file writer is not yet an
atomic-replacement writer; do not interrupt signing/encryption while it is
writing, and keep a recoverable source copy for important artifacts.

## Testing

Each module's test executable is placed under ROOT/tests. Runtime fixtures,
temporary encrypted payloads, and intermediate files are created under /tmp.
Permanent test source files stay in the module's tests/ directory.


## Deployment orchestration

`boot/deploy.sh` is the end-to-end host-side deployment coordinator. It builds
boot outputs, imports the XML against the selected `IMAGE`, obtains the NXFS
partition GUID from the generated NBT, signs/verifies NBT and NCFG, signs and
packages encrypted NBM copies, stages the EFI tree, then calls
`make -C vm deploy IMAGE=...` to copy EFI files and signed kernel/driver
payloads into the persistent disk image. It does not create or overwrite
`boot.ini`. The OS entry uses the same braced NXFS GUID in its NBT module path,
NBM filename, and NCFG filename. Recovery remains `Recovery.nbm` with a blank
NBT entry ID until recovery identity is designed.
