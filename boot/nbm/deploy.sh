#!/usr/bin/env bash
# NBM owns module signing, encryption, device wrapping and NBM staging.
# NBM_PREPARE_ONLY=1 performs the development/package phase without a device.
set -euo pipefail
umask 077

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
EFI_STAGE="${EFI_STAGE:-$ROOT/boot/build/mnt_efi/EFI}"
NBT_FILE="$ROOT/boot/nbt/files/nebulon.nbt"
FILES_DIR="$ROOT/boot/nbm/files"
NBM_KEY="${NBM_SIGNING_KEY:-$ROOT/crypto/key-management/security/nbm/keys/signing.priv.pem}"
DEVICE_PUBLIC_KEY="${DEVICE_PUBLIC_KEY:-}"
PREPARED_DIR="${NBM_PREPARED_DIR:-$ROOT/boot/build/nbm-prepared}"
PREPARE_ONLY="${NBM_PREPARE_ONLY:-0}"
KEYMGMT="$ROOT/crypto/key-management/build/bin/nebkey"
NBT_TOOL="$ROOT/tools/nbt"
NBM_TOOL="$ROOT/tools/nbm"
TMP="$(mktemp -d /tmp/nebulon-nbm-deploy.XXXXXX)"
trap 'rm -rf "$TMP"' EXIT

make -C "$ROOT/boot/nbm" all tools
[[ -s "$NBT_FILE" ]] || { echo "ERROR: NBT must be generated before NBM deployment: $NBT_FILE" >&2; exit 2; }
[[ -s "$NBM_KEY" ]] || { echo "ERROR: NBM signing key missing: $NBM_KEY" >&2; exit 2; }
[[ -x "$NBT_TOOL" && -x "$NBM_TOOL" ]] || { echo "ERROR: build NBT/NBM tools first." >&2; exit 1; }

LIST="$("$NBT_TOOL" list "$NBT_FILE")"
GUID="$(printf '%s\n' "$LIST" | awk '/^ID/ {gsub(/[[:space:]]/, "", $3); if ($3 !~ /^0+(-0+)*$/) {print $3; exit}}')"
[[ "$GUID" =~ ^[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}$ ]] || {
  echo "ERROR: unable to obtain NXFS GUID from generated NBT." >&2; exit 1;
}

make -C "$ROOT/crypto/key-management" all
[[ -x "$KEYMGMT" ]] || { echo "ERROR: nebkey was not built."; exit 1; }

if [[ "$PREPARE_ONLY" == "1" ]]; then
  # Development phase: sign, generate each DEK, encrypt each NBM and retain
  # the transient NBKM keyfiles only until device binding is complete.
  rm -rf "$PREPARED_DIR"
  install -d -m 0700 "$PREPARED_DIR"
  for item in Nebulon_OS Recovery; do
    source="$FILES_DIR/$item.nbm"
    [[ -s "$source" ]] || { echo "ERROR: missing NBM source: $source" >&2; exit 2; }
    "$NBM_TOOL" sign -in "$source" -key "$NBM_KEY"
    "$NBM_TOOL" verify "$source"
    key="$TMP/$item.nbkm"
    payload="$TMP/$item.nbm"
    "$KEYMGMT" encryption nbkm-generate "$key"
    cp "$source" "$payload"
    "$NBM_TOOL" encrypt -key "$key" "$payload"
    install -m 0600 "$key" "$PREPARED_DIR/$item.nbkm"
    install -m 0600 "$payload" "$PREPARED_DIR/$item.nben"
    echo "Prepared encrypted NBM payload and transient DEK: $item"
  done
  echo "NBM development packaging complete; device TPM binding is pending."
  exit 0
fi

[[ -n "$DEVICE_PUBLIC_KEY" && -s "$DEVICE_PUBLIC_KEY" ]] || {
  echo "ERROR: set DEVICE_PUBLIC_KEY to the target device TPM wrapping public key." >&2; exit 2;
}
mkdir -p "$EFI_STAGE/NEBULON/manifest" "$FILES_DIR"

for item in Nebulon_OS Recovery; do
  source="$FILES_DIR/$item.nbm"
  [[ -s "$source" ]] || { echo "ERROR: missing NBM source: $source" >&2; exit 2; }

  key="$TMP/$item.nbkm"
  payload="$TMP/$item.nbm"
  if [[ -s "$PREPARED_DIR/$item.nbkm" && -s "$PREPARED_DIR/$item.nben" ]]; then
    # Already signed and encrypted during development packaging. Do not sign
    # the source a second time or alter the payload bound to this DEK.
    cp "$PREPARED_DIR/$item.nbkm" "$key"
    cp "$PREPARED_DIR/$item.nben" "$payload"
  else
    # Standalone deployment fallback when no separate development phase ran.
    "$NBM_TOOL" sign -in "$source" -key "$NBM_KEY"
    "$NBM_TOOL" verify "$source"
    "$KEYMGMT" encryption nbkm-generate "$key"
    cp "$source" "$payload"
    "$NBM_TOOL" encrypt -key "$key" "$payload"
  fi

  "$NBM_TOOL" package --payload "$payload" --keyfile "$key" \
    --device-public-key "$DEVICE_PUBLIC_KEY" --output "$TMP/$item.final.nbm"
done

# Preserve the deployable, device-bound outputs in the format's files/ folder.
# The OS module is keyed to the NBT NXFS identity; Recovery keeps its stable name.
install -m 0644 "$TMP/Nebulon_OS.final.nbm" "$FILES_DIR/{$GUID}.nbm"
install -m 0644 "$TMP/Recovery.final.nbm" "$FILES_DIR/Recovery.nbm"

# Stage exact copies into the EFI manifest directory.
install -m 0644 "$FILES_DIR/{$GUID}.nbm" "$EFI_STAGE/NEBULON/manifest/{$GUID}.nbm"
install -m 0644 "$FILES_DIR/Recovery.nbm" "$EFI_STAGE/NEBULON/manifest/Recovery.nbm"
cmp -s "$FILES_DIR/{$GUID}.nbm" "$EFI_STAGE/NEBULON/manifest/{$GUID}.nbm"
cmp -s "$FILES_DIR/Recovery.nbm" "$EFI_STAGE/NEBULON/manifest/Recovery.nbm"
rm -rf "$PREPARED_DIR"
printf 'NBM files stored in files/ and staged for NXFS identity {%s}; device wrapping completed.\n' "$GUID"
