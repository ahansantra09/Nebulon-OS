#!/usr/bin/env bash
# Build, sign, package and stage the boot chain for one target disk image.
# The NXFS partition GUID is read from the selected IMAGE by the NBT XML
# importer; every GUID-named boot artifact is derived from that generated NBT.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="${IMAGE:-$ROOT/vm/Nebulon.img}"
EFI_STAGE="$ROOT/boot/build/mnt_efi/EFI"
NBT_SOURCE="$ROOT/boot/nbt/files/nebulon.xml"
NBT_FILE="$ROOT/boot/nbt/files/nebulon.nbt"
NCFG_INI="$ROOT/boot/ncfg/files/boot.ini"
TMP="$(mktemp -d /tmp/nebulon-deploy.XXXXXX)"
MOUNTED=0
LOOP_DEV=""

DEVICE_PUBLIC_KEY="${DEVICE_PUBLIC_KEY:-}"
NBM_SIGNING_KEY="${NBM_SIGNING_KEY:-$ROOT/crypto/key-management/security/nbm/keys/signing.priv.pem}"
NBT_SIGNING_KEY="${NBT_SIGNING_KEY:-$ROOT/crypto/key-management/security/nbt/keys/signing.priv.pem}"
NCFG_SIGNING_KEY="${NCFG_SIGNING_KEY:-$ROOT/crypto/key-management/security/ncfg/keys/signing.priv.pem}"
KEYMGMT="$ROOT/crypto/key-management/build/bin/nebkey"

cleanup() {
  if [[ "$MOUNTED" -eq 1 ]]; then sudo umount "$ROOT/boot/build/mnt_efi" || true; fi
  if [[ -n "$LOOP_DEV" ]]; then sudo losetup -d "$LOOP_DEV" || true; fi
  rm -rf "$TMP"
}
trap cleanup EXIT

[[ -s "$IMAGE" ]] || { echo "ERROR: target disk image not found: $IMAGE" >&2; exit 2; }
[[ -s "$NBT_SOURCE" ]] || { echo "ERROR: missing NBT XML source: $NBT_SOURCE" >&2; exit 2; }
[[ -s "$NCFG_INI" ]] || { echo "ERROR: existing NCFG INI source is required: $NCFG_INI" >&2; exit 2; }
[[ -n "$DEVICE_PUBLIC_KEY" && -s "$DEVICE_PUBLIC_KEY" ]] || {
  echo "ERROR: set DEVICE_PUBLIC_KEY to the target device TPM wrapping public key." >&2; exit 2;
}
for key in "$NBM_SIGNING_KEY" "$NBT_SIGNING_KEY" "$NCFG_SIGNING_KEY"; do
  [[ -s "$key" ]] || { echo "ERROR: signing key not found: $key" >&2; exit 2; }
done

echo "[1/7] Build boot modules and tools; import NBT XML against the selected image"
NEBULON_IMAGE="$IMAGE" make -C "$ROOT/boot" all
[[ -x "$ROOT/tools/nbm" && -x "$ROOT/tools/nbt" && -x "$ROOT/tools/ncfg" ]] || {
  echo "ERROR: unified nbm/nbt/ncfg tools were not built." >&2; exit 1;
}

echo "[2/7] Read the NXFS partition GUID from the newly generated NBT"
GUID="$("$ROOT/tools/nbt" list "$NBT_FILE" | awk '/^ID/ { gsub(/[[:space:]]/, "", $3); print $3; exit }')"
[[ "$GUID" =~ ^[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}$ ]] || {
  echo "ERROR: NBT did not contain a valid NXFS partition GUID (got: '$GUID')." >&2; exit 1;
}
echo "NXFS GUID: {$GUID}"

echo "[3/7] Sign and verify NBT"
"$ROOT/tools/nbt" sign -in "$NBT_FILE" -key "$NBT_SIGNING_KEY"
"$ROOT/tools/nbt" verify "$NBT_FILE"

echo "[4/7] Build NCFG from the existing INI, then sign and verify it"
NCFG_FILE="$TMP/{$GUID}.ncfg"
"$ROOT/tools/ncfg" build "$NCFG_INI" "$NCFG_FILE" --mutable Boot.fail
"$ROOT/tools/ncfg" sign -in "$NCFG_FILE" -key "$NCFG_SIGNING_KEY"
"$ROOT/tools/ncfg" verify "$NCFG_FILE"

echo "[5/7] Sign NBM sources and package encrypted deployment copies"
[[ -x "$KEYMGMT" ]] || make -C "$ROOT/crypto/key-management" all
[[ -x "$KEYMGMT" ]] || { echo "ERROR: nebkey was not built." >&2; exit 1; }
for item in Nebulon_OS Recovery; do
  source="$ROOT/boot/nbm/files/$item.nbm"
  [[ -s "$source" ]] || { echo "ERROR: missing NBM source: $source" >&2; exit 1; }
  "$ROOT/tools/nbm" sign -in "$source" -key "$NBM_SIGNING_KEY"
  key="$TMP/$item.nbkm"
  payload="$TMP/$item.nbm"
  "$KEYMGMT" encryption nbkm-generate "$key"
  cp "$source" "$payload"
  "$ROOT/tools/nbm" encrypt -key "$key" "$payload"
  "$ROOT/tools/nbm" package --payload "$payload" --keyfile "$key" \
    --device-public-key "$DEVICE_PUBLIC_KEY" --output "$TMP/$item.final.nbm"
done

echo "[6/7] Stage all boot artifacts with the same GUID"
[[ -d "$EFI_STAGE" ]] || { echo "ERROR: missing EFI staging tree: $EFI_STAGE. Build the loader first." >&2; exit 1; }
mkdir -p "$EFI_STAGE/NEBULON/manifest" "$EFI_STAGE/NEBULON/Configuration"
install -m 0644 "$TMP/Nebulon_OS.final.nbm" "$EFI_STAGE/NEBULON/manifest/{$GUID}.nbm"
install -m 0644 "$TMP/Recovery.final.nbm" "$EFI_STAGE/NEBULON/manifest/Recovery.nbm"
install -m 0644 "$NCFG_FILE" "$EFI_STAGE/NEBULON/Configuration/{$GUID}.ncfg"
install -m 0644 "$NBT_FILE" "$EFI_STAGE/NEBULON/nebulon.nbt"

echo "[7/7] Deploy EFI staging tree and signed system payloads into the target image"
make -C "$ROOT/vm" deploy IMAGE="$IMAGE"
echo "Deployment completed for NXFS GUID {$GUID}."
