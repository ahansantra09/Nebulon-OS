#!/usr/bin/env bash
# NBA owns splash generation, signing, verification and EFI staging.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
EFI_STAGE="${EFI_STAGE:-$ROOT/boot/build/mnt_efi/EFI}"
KEY="${NBA_SIGNING_KEY:-$ROOT/crypto/key-management/security/nba/keys/signing.priv.pem}"
TOOL="$ROOT/tools/nba"
SPLASH="$ROOT/boot/nba/files/splash.nba"

[[ -s "$KEY" ]] || { echo "ERROR: NBA signing key missing: $KEY" >&2; exit 2; }
make -C "$ROOT/boot/nba" files tools
[[ -x "$TOOL" && -s "$SPLASH" ]] || { echo "ERROR: NBA tool or generated splash missing." >&2; exit 1; }

"$TOOL" sign -in "$SPLASH" -key "$KEY"
"$TOOL" verify "$SPLASH"

mkdir -p "$EFI_STAGE/NEBULON"
install -m 0644 "$SPLASH" "$EFI_STAGE/NEBULON/display"
echo "Staged signed NBA splash."
