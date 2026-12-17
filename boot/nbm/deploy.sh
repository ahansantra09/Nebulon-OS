#!/usr/bin/env bash
# NBM owns module signing, encryption/package creation and NBM staging.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
EFI_STAGE="${EFI_STAGE:-$ROOT/boot/build/mnt_efi/EFI}"
NBT_FILE="$ROOT/boot/nbt/files/nebulon.nbt"
NBM_KEY="${NBM_SIGNING_KEY:-$ROOT/crypto/key-management/security/nbm/keys/signing.priv.pem}"
DEVICE_PUBLIC_KEY="${DEVICE_PUBLIC_KEY:-}"
KEYMGMT="$ROOT/crypto/key-management/build/bin/nebkey"
NBT_TOOL="$ROOT/tools/nbt"
NBM_TOOL="$ROOT/tools/nbm"
TMP="$(mktemp -d /tmp/nebulon-nbm-deploy.XXXXXX)"
trap 'rm -rf "$TMP"' EXIT

make -C "$ROOT/boot/nbm" all tools
[[ -s "$NBT_FILE" ]] || { echo "ERROR: NBT must be generated before NBM deployment: $NBT_FILE" >&2; exit 2; }
[[ -s "$NBM_KEY" ]] || { echo "ERROR: NBM signing key missing: $NBM_KEY" >&2; exit 2; }
[[ -n "$DEVICE_PUBLIC_KEY" && -s "$DEVICE_PUBLIC_KEY" ]] || {
  echo "ERROR: set DEVICE_PUBLIC_KEY to the target device TPM wrapping public key." >&2; exit 2;
}
[[ -x "$NBT_TOOL" && -x "$NBM_TOOL" ]] || { echo "ERROR: build NBT/NBM tools first." >&2; exit 1; }

LIST="$("$NBT_TOOL" list "$NBT_FILE")"
GUID="$(printf '%s\n' "$LIST" | awk '/^ID/ {gsub(/[[:space:]]/, "", $3); if ($3 !~ /^0+(-0+)*$/) {print $3; exit}}')"
[[ "$GUID" =~ ^[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}$ ]] || {
  echo "ERROR: unable to obtain NXFS GUID from generated NBT." >&2; exit 1;
}

make -C "$ROOT/crypto/key-management" all
[[ -x "$KEYMGMT" ]] || { echo "ERROR: nebkey was not built." >&2; exit 1; }

mkdir -p "$EFI_STAGE/NEBULON/manifest"
for item in Nebulon_OS Recovery; do
  source="$ROOT/boot/nbm/files/$item.nbm"
  [[ -s "$source" ]] || { echo "ERROR: missing NBM source: $source" >&2; exit 2; }
  "$NBM_TOOL" sign -in "$source" -key "$NBM_KEY"
  "$NBM_TOOL" verify "$source"
  key="$TMP/$item.nbkm"
  payload="$TMP/$item.nbm"
  "$KEYMGMT" encryption nbkm-generate "$key"
  cp "$source" "$payload"
  "$NBM_TOOL" encrypt -key "$key" "$payload"
  "$NBM_TOOL" package --payload "$payload" --keyfile "$key" \
    --device-public-key "$DEVICE_PUBLIC_KEY" --output "$TMP/$item.final.nbm"
done

# Braces are literal characters in the normal OS module filename.
install -m 0644 "$TMP/Nebulon_OS.final.nbm" "$EFI_STAGE/NEBULON/manifest/{$GUID}.nbm"
# Recovery intentionally keeps its stable name and zero/blank NBT identity.
install -m 0644 "$TMP/Recovery.final.nbm" "$EFI_STAGE/NEBULON/manifest/Recovery.nbm"
printf 'Staged NBM files for NXFS identity {%s}.\n' "$GUID"
