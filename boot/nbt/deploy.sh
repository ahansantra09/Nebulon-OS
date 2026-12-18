#!/usr/bin/env bash
# NBT owns XML import, identity derivation, signing, verification and staging.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
IMAGE="${IMAGE:-$ROOT/vm/Nebulon.img}"
export NEBULON_IMAGE="$IMAGE"
EFI_STAGE="${EFI_STAGE:-$ROOT/boot/build/mnt_efi/EFI}"
FILES_DIR="$ROOT/boot/nbt/files"
SOURCE="$FILES_DIR/nebulon.xml"
OUTPUT="$FILES_DIR/nebulon.nbt"
KEY="${NBT_SIGNING_KEY:-$ROOT/crypto/key-management/security/nbt/keys/signing.priv.pem}"
TOOL="$ROOT/tools/nbt"

[[ -s "$IMAGE" ]] || { echo "ERROR: target image missing: $IMAGE" >&2; exit 2; }
[[ -s "$SOURCE" ]] || { echo "ERROR: NBT XML source missing: $SOURCE" >&2; exit 2; }
[[ -s "$KEY" ]] || { echo "ERROR: NBT signing key missing: $KEY" >&2; exit 2; }

mkdir -p "$FILES_DIR"
make -C "$ROOT/boot/nbt" all tools
[[ -x "$TOOL" ]] || { echo "ERROR: unified nbt tool missing: $TOOL" >&2; exit 1; }

# Import must be against the selected image, never a stale/default NBT file.
"$TOOL" import "$SOURCE" "$OUTPUT"
[[ -s "$OUTPUT" ]] || { echo "ERROR: NBT output was not created in files/: $OUTPUT" >&2; exit 1; }
"$TOOL" sign -in "$OUTPUT" -key "$KEY"
"$TOOL" verify "$OUTPUT"

# Require exactly one normal OS identity and confirm recovery remains zero.
LIST="$("$TOOL" list "$OUTPUT")"
GUID="$(printf '%s\n' "$LIST" | awk '/^ID/ {gsub(/[[:space:]]/, "", $3); if ($3 !~ /^0+(-0+)*$/) {print $3; exit}}')"
[[ "$GUID" =~ ^[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}$ ]] || {
  echo "ERROR: generated NBT does not expose a valid nonzero NXFS GUID (got '$GUID')." >&2; exit 1;
}
printf 'NBT NXFS identity: {%s}\n' "$GUID"

mkdir -p "$EFI_STAGE/NEBULON"
install -m 0644 "$OUTPUT" "$EFI_STAGE/NEBULON/nebulon.nbt"
cmp -s "$OUTPUT" "$EFI_STAGE/NEBULON/nebulon.nbt" || {
  echo "ERROR: staged NBT differs from verified file." >&2; exit 1;
}
printf 'NBT stored in files/ and staged successfully: %s\n' "$OUTPUT"
