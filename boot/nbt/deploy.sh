#!/usr/bin/env bash
# NBT owns XML import, identity derivation, signing, verification and staging.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
IMAGE="${IMAGE:-$ROOT/vm/Nebulon.img}"
EFI_STAGE="${EFI_STAGE:-$ROOT/boot/build/mnt_efi/EFI}"
SOURCE="$ROOT/boot/nbt/files/nebulon.xml"
OUTPUT="$ROOT/boot/nbt/files/nebulon.nbt"
KEY="${NBT_SIGNING_KEY:-$ROOT/crypto/key-management/security/nbt/keys/signing.priv.pem}"
TOOL="$ROOT/tools/nbt"

[[ -s "$IMAGE" ]] || { echo "ERROR: target image missing: $IMAGE" >&2; exit 2; }
[[ -s "$SOURCE" ]] || { echo "ERROR: NBT XML source missing: $SOURCE" >&2; exit 2; }
[[ -s "$KEY" ]] || { echo "ERROR: NBT signing key missing: $KEY" >&2; exit 2; }

NEBULON_IMAGE="$IMAGE" make -C "$ROOT/boot/nbt" files tools
[[ -x "$TOOL" ]] || { echo "ERROR: unified nbt tool missing: $TOOL" >&2; exit 1; }

# Import must be against the selected image, never a stale/default NBT file.
NEBULON_IMAGE="$IMAGE" "$TOOL" import "$SOURCE" "$OUTPUT"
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
