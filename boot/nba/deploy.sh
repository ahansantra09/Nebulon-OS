#!/usr/bin/env bash
# Build, sign, verify and stage the Nebulon boot animation.
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd -- "$SCRIPT_DIR/../.." && pwd)"
NBA_DIR="$ROOT/boot/nba"

SOURCE="${NBA_SOURCE:-$NBA_DIR/files/sources/logo_animation.mp4}"
OUTPUT="${NBA_OUTPUT:-$NBA_DIR/files/logo_animation.nba}"
MANIFEST_OUTPUT="${OUTPUT}m"
SIGNING_KEY="${NBA_SIGNING_KEY:-$ROOT/crypto/key-management/security/nba/keys/signing.priv.pem}"
EFI_STAGE="${EFI_STAGE:-$ROOT/boot/build/mnt_efi/EFI}"
NBA_TOOL="$NBA_DIR/build/bin/nba"

fail() { printf 'NBA deploy: ERROR: %s\n' "$*" >&2; exit 1; }

[[ -s "$SOURCE" ]] || fail "source MP4 not found or empty: $SOURCE"
[[ -s "$SIGNING_KEY" ]] || fail "NBA signing key not found or empty: $SIGNING_KEY"
command -v make >/dev/null 2>&1 || fail "make is required"
command -v ffmpeg >/dev/null 2>&1 || fail "ffmpeg is required"
command -v ffprobe >/dev/null 2>&1 || fail "ffprobe is required"

mkdir -p "$NBA_DIR/files"
printf '[NBA 1/5] Building NBA tools and libraries\n'
make -C "$NBA_DIR" all

[[ -x "$NBA_TOOL" ]] || fail "NBA executable was not produced: $NBA_TOOL"

printf '[NBA 2/5] Encoding %s\n' "$SOURCE"
"$NBA_TOOL" build "$SOURCE" "$OUTPUT" \
    --target-fps 60 \
    --keyframe-interval 60 \
    --tile-size 32 \
    --verify

[[ -s "$OUTPUT" ]] || fail "NBA output was not created in files/: $OUTPUT"

printf '[NBA 3/5] Signing output in files/\n'
"$NBA_TOOL" sign -in "$OUTPUT" -key "$SIGNING_KEY"

printf '[NBA 4/5] Verifying signed output and frame manifest\n'
"$NBA_TOOL" verify "$OUTPUT"
[[ -s "$MANIFEST_OUTPUT" ]] || fail "signed frame manifest missing: $MANIFEST_OUTPUT"

printf '[NBA 5/5] Staging verified animation for EFI deployment\n'
DEST="$EFI_STAGE/NEBULON/display/logo_animation.nba"
install -D -m 0644 "$OUTPUT" "$DEST"
cmp -s "$OUTPUT" "$DEST" || fail "staged animation differs from verified build"
install -D -m 0644 "$MANIFEST_OUTPUT" "${DEST}m"
cmp -s "$MANIFEST_OUTPUT" "${DEST}m" || fail "staged frame manifest differs from signed build"

printf '\nNBA deployment successful.\n'
printf '  Source:  %s\n' "$SOURCE"
printf '  Output:  %s\n' "$OUTPUT"
printf '  Staged:  %s\n' "$DEST"
printf '  Manifest: %s\n' "${DEST}m"
printf '  Bytes:   %s\n' "$(wc -c < "$OUTPUT" | tr -d ' ')"
