#!/usr/bin/env bash
# NCFG owns INI conversion, signing, verification and GUID-based staging.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
EFI_STAGE="${EFI_STAGE:-$ROOT/boot/build/mnt_efi/EFI}"
NBT_FILE="$ROOT/boot/nbt/files/nebulon.nbt"
FILES_DIR="$ROOT/boot/ncfg/files"
INI="$FILES_DIR/boot.ini"
KEY="${NCFG_SIGNING_KEY:-$ROOT/crypto/key-management/security/ncfg/keys/signing.priv.pem}"
NBT_TOOL="$ROOT/tools/nbt"
NCFG_TOOL="$ROOT/tools/ncfg"

make -C "$ROOT/boot/ncfg" tools
[[ -s "$NBT_FILE" ]] || { echo "ERROR: NBT must be generated before NCFG deployment." >&2; exit 2; }
[[ -s "$INI" ]] || { echo "ERROR: existing NCFG INI source is required: $INI" >&2; exit 2; }
[[ -s "$KEY" ]] || { echo "ERROR: NCFG signing key missing: $KEY" >&2; exit 2; }
[[ -x "$NBT_TOOL" && -x "$NCFG_TOOL" ]] || { echo "ERROR: build NBT/NCFG tools first." >&2; exit 1; }

LIST="$("$NBT_TOOL" list "$NBT_FILE")"
GUID="$(printf '%s\n' "$LIST" | awk '/^ID/ {gsub(/[[:space:]]/, "", $3); if ($3 !~ /^0+(-0+)*$/) {print $3; exit}}')"
[[ "$GUID" =~ ^[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}$ ]] || {
  echo "ERROR: unable to obtain NXFS GUID from generated NBT." >&2; exit 1;
}

mkdir -p "$FILES_DIR"
OUTPUT="$FILES_DIR/{$GUID}.ncfg"
"$NCFG_TOOL" build "$INI" "$OUTPUT" --mutable Boot.fail
[[ -s "$OUTPUT" ]] || { echo "ERROR: NCFG build did not create $OUTPUT" >&2; exit 1; }
"$NCFG_TOOL" sign -in "$OUTPUT" -key "$KEY"
"$NCFG_TOOL" verify "$OUTPUT"

DEST="$EFI_STAGE/NEBULON/Configuration/{$GUID}.ncfg"
install -D -m 0644 "$OUTPUT" "$DEST"
cmp -s "$OUTPUT" "$DEST" || { echo "ERROR: staged NCFG differs from verified file." >&2; exit 1; }
printf 'NCFG stored in files/ and staged for NXFS identity {%s}.\n' "$GUID"
