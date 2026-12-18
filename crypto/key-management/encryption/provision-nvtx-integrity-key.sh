#!/usr/bin/env bash
set -euo pipefail
umask 077

if [[ $# -lt 3 || $# -gt 4 ]]; then
  echo "Usage: $0 <device-wrapping-public.pem> <device-key-id-hex-file> <output.nvk> [ci-raw-key-output]" >&2
  exit 2
fi
DEVICE_PUBLIC="$1"
DEVICE_ID_HEX="$2"
OUTPUT="$3"
CI_KEY_OUTPUT="${4:-}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
NEBKEY="${NEBKEY:-$ROOT/crypto/key-management/build/bin/nebkey}"
for file in "$DEVICE_PUBLIC" "$DEVICE_ID_HEX"; do
  [[ -s "$file" ]] || { echo "Missing required device identity input: $file" >&2; exit 1; }
done
[[ -x "$NEBKEY" ]] || { echo "Build nebkey first: make -C crypto/key-management" >&2; exit 1; }

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
KEYFILE="$TMP/nvtx-integrity.nbkm"
DEVICE_ID="$TMP/device-id.bin"
WRAPPED="$TMP/wrapped.bin"
BLOB="$TMP/nvtx-integrity.nvk"

"$NEBKEY" encryption nbkm-generate "$KEYFILE"
DEVICE_ID_TEXT="$(tr -d '[:space:]' < "$DEVICE_ID_HEX")"
[[ "$DEVICE_ID_TEXT" =~ ^[0-9a-fA-F]{32}$ ]] || {
  echo "Device key ID must contain exactly 32 hexadecimal characters." >&2
  exit 1
}
printf '%s' "$DEVICE_ID_TEXT" | xxd -r -p > "$DEVICE_ID"
[[ "$(stat -c %s "$DEVICE_ID")" -eq 16 ]] || {
  echo "Device key ID must contain exactly 32 hexadecimal characters." >&2
  exit 1
}
openssl pkeyutl -encrypt -pubin -inkey "$DEVICE_PUBLIC" \
  -in "$KEYFILE" -out "$WRAPPED" \
  -pkeyopt rsa_padding_mode:oaep \
  -pkeyopt rsa_oaep_md:sha256 \
  -pkeyopt rsa_mgf1_md:sha256
[[ "$(stat -c %s "$WRAPPED")" -eq 384 ]] || {
  echo "TPM RSA-3072 wrapping produced an unexpected ciphertext size." >&2
  exit 1
}
{
  printf 'NVK1'
  cat "$DEVICE_ID"
  cat "$WRAPPED"
} > "$BLOB"
[[ "$(stat -c %s "$BLOB")" -eq 404 ]]
mkdir -p "$(dirname "$OUTPUT")"
install -m 0644 "$BLOB" "$OUTPUT"

# CI may request a short-lived raw key to authenticate its host-side log
# parser. This output is never copied into the ESP or an Actions artifact.
if [[ -n "$CI_KEY_OUTPUT" ]]; then
  dd if="$KEYFILE" of="$CI_KEY_OUTPUT" bs=1 skip=50 count=32 status=none
  chmod 0600 "$CI_KEY_OUTPUT"
fi

echo "NVTX vTPM integrity envelope created: $OUTPUT"
echo "The 32-byte HMAC key is wrapped to the target TPM; no private key is exported."
