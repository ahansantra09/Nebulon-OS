#!/usr/bin/env bash
# NCFG owns INI conversion, signing, verification and GUID-based staging.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
EFI_STAGE="${EFI_STAGE:-$ROOT/boot/build/mnt_efi/EFI}"
NBT_FILE="$ROOT/boot/nbt/files/nebulon.nbt"
INI="$ROOT/boot/ncfg/files/boot.ini"
KEY="${NCFG_SIGNING_KEY:-$ROOT/crypto/key-management/security/ncfg/keys/signing.priv.pem}"
NBT_TOOL="$ROOT/tools/nbt"
NCFG_TOOL="$ROOT/tools/ncfg"
TMP="$(mktemp -d /tmp/nebulon-ncfg-deploy.XXXXXX)"
trap 'rm -rf "$TMP"' EXIT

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

OUTPUT="$TMP/{$GUID}.ncfg"
"$NCFG_TOOL" build "$INI" "$OUTPUT" --mutable Boot.fail
"$NCFG_TOOL" sign -in "$OUTPUT" -key "$KEY"
"$NCFG_TOOL" verify "$OUTPUT"

mkdir -p "$EFI_STAGE/NEBULON/Configuration"
install -m 0644 "$OUTPUT" "$EFI_STAGE/NEBULON/Configuration/{$GUID}.ncfg"
printf 'Staged NCFG for NXFS identity {%s}.\n' "$GUID"
