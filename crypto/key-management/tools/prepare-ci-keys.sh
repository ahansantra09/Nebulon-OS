#!/usr/bin/env bash
# Generate disposable per-run signing identities and re-anchor the CI build.
# This script is for QEMU/OVMF development tests only. Never use these keys
# for a consumer release; production signing belongs in an offline/HSM signer.
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)"
OUT="${1:?usage: prepare-ci-keys.sh OUTPUT_DIRECTORY}"
mkdir -p "$OUT"
chmod 0700 "$OUT"

make -C "$ROOT/crypto/key-management" all
KEYGEN="$ROOT/crypto/key-management/build/bin/nebkey"
ANCHORS="$ROOT/boot/crypto/verification/src/neb_verify.c"
test -x "$KEYGEN"
test -s "$ANCHORS"

roles=(nbm stage2 nbt ncfg nba nkrn nbdrv)
for role in "${roles[@]}"; do
    "$KEYGEN" signing generate "$role" "$OUT/$role" >/dev/null
    chmod 0600 "$OUT/$role.priv.pem"
done

raw_public_hex() {
    openssl pkey -pubin -in "$1" -outform DER \
        | tail -c 32 \
        | od -An -v -tx1 \
        | tr -d ' \n'
}

replace_anchor() {
    local role="$1" anchor="$2" hex bytes i
    hex="$(raw_public_hex "$OUT/$role.pub.pem")"
    [[ "${#hex}" -eq 64 ]] || {
        echo "Invalid Ed25519 public-key length for $role" >&2
        exit 1
    }
    bytes=""
    for ((i=0; i<64; i+=2)); do
        bytes+="0x${hex:i:2}, "
    done
    ANCHOR_NAME="$anchor" PUBKEY_BYTES="$bytes" \
        perl -0pi -e '
            my $name = $ENV{ANCHOR_NAME};
            my $bytes = $ENV{PUBKEY_BYTES};
            s{(static const uint8_t \Q$name\E\[32\] = \{).*?(\n\};)}
             {$1\n    $bytes$2}s
                or die "could not replace trust anchor $name\n";
        ' "$ANCHORS"
}

replace_anchor nbm TRUSTED_PUBKEY
replace_anchor stage2 STAGE2_TRUSTED_PUBKEY
replace_anchor nbt NBT_TRUSTED_PUBKEY
replace_anchor ncfg NCFG_TRUSTED_PUBKEY
replace_anchor nba NBA_TRUSTED_PUBKEY
replace_anchor nkrn NKRN_TRUSTED_PUBKEY
replace_anchor nbdrv NBDRV_TRUSTED_PUBKEY

echo "Generated seven ephemeral role-separated Ed25519 identities in $OUT"
echo "Re-anchored the disposable CI build; no private key was written into the repository."
