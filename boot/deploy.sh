#!/usr/bin/env bash
# Build and stage the protected NBM payloads, then deploy through vm/Makefile.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
NBM_DIR="$ROOT/boot/nbm"
NBM_TOOL="$ROOT/tools/nbm"
KEYMGMT="$ROOT/crypto/key-management/build/bin/nebkey"
DEVICE_PUBLIC_KEY="${DEVICE_PUBLIC_KEY:-}"
IMAGE="${IMAGE:-$ROOT/vm/Nebulon.img}"
NBT_FILE="${NBT_FILE:-$ROOT/boot/nbt/files/nebulon.nbt}"
SIGNING_KEY="${SIGNING_KEY:-$ROOT/crypto/key-management/security/nbm/keys/signing.priv.pem}"

if [[ -z "$DEVICE_PUBLIC_KEY" || ! -s "$DEVICE_PUBLIC_KEY" ]]; then
  echo "ERROR: set DEVICE_PUBLIC_KEY to the target device TPM wrapping public key." >&2
  exit 2
fi
[[ -s "$IMAGE" ]] || { echo "ERROR: VM image not found: $IMAGE" >&2; exit 2; }
[[ -s "$SIGNING_KEY" ]] || { echo "ERROR: NBM signing key not found: $SIGNING_KEY" >&2; exit 2; }

echo "[1/6] Build boot outputs and publish format tools"
make -C "$ROOT/boot" all
[[ -x "$NBM_TOOL" ]] || { echo "ERROR: tools/nbm was not built." >&2; exit 1; }
[[ -x "$KEYMGMT" ]] || make -C "$ROOT/crypto/key-management" all

TMP="$(mktemp -d /tmp/nebulon-nbm-deploy.XXXXXX)"
MOUNTED=0
LOOP_DEV=""
cleanup() {
  if [[ "$MOUNTED" -eq 1 ]]; then sudo umount "$ROOT/boot/build/mnt_efi" || true; fi
  if [[ -n "$LOOP_DEV" ]]; then sudo losetup -d "$LOOP_DEV" || true; fi
  rm -rf "$TMP"
}
trap cleanup EXIT

echo "[2/6] Resolve NBM manifest identity"
GUID="$("$ROOT/tools/nbt" list "$NBT_FILE" 2>/dev/null | awk '/^ID/ { gsub(/[[:space:]]/, "", $3); print $3; exit }')"
[[ -n "$GUID" ]] || { echo "ERROR: unable to read partition GUID from NBT." >&2; exit 1; }

for item in Nebulon_OS Recovery; do
  source="$ROOT/boot/nbm/files/$item.nbm"
  [[ -s "$source" ]] || { echo "ERROR: missing NBM: $source" >&2; exit 1; }
  echo "[3/6] Sign $item in place"
  "$NBM_TOOL" sign -in "$source" -key "$SIGNING_KEY"
done

echo "[4/6] Create independent DEKs and encrypt temporary copies in place"
for item in Nebulon_OS Recovery; do
  key="$TMP/$item.nbkm"
  payload="$TMP/$item.nbm"
  "$KEYMGMT" encryption nbkm-generate "$key"
  cp "$ROOT/boot/nbm/files/$item.nbm" "$payload"
  "$NBM_TOOL" encrypt -key "$key" "$payload"
  "$NBM_TOOL" package --payload "$payload" --keyfile "$key" \
    --device-public-key "$DEVICE_PUBLIC_KEY" --output "$TMP/$item.final.nbm"
done

echo "[5/6] Prepare EFI staging tree"
STAGE="$ROOT/boot/build/mnt_efi/EFI"
[[ -d "$STAGE" ]] || { echo "ERROR: missing EFI staging tree: $STAGE. Build/stage the loader first." >&2; exit 1; }
mkdir -p "$STAGE/NEBULON/manifest"
install -m 0644 "$TMP/Nebulon_OS.final.nbm" "$STAGE/NEBULON/manifest/{$GUID}.nbm"
install -m 0644 "$TMP/Recovery.final.nbm" "$STAGE/NEBULON/manifest/Recovery.nbm"

echo "[6/6] Deploy staged EFI and system payloads through VM manager"
make -C "$ROOT/vm" deploy IMAGE="$IMAGE"
echo "NBM deployment completed."
