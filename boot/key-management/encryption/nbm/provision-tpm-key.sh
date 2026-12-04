#!/usr/bin/env bash
# Provision Nebulon's boot encryption key into TPM NV, bound to current PCR 7.
# Run on the target machine after booting with UEFI Secure Boot enabled.
set -euo pipefail
INDEX="0x01800001"
KEYFILE="\${1:-boot/key-management/encryption/nbm/keys/encryption.key}"
REPLACE="\${2:-}"
if [[ ! -r "$KEYFILE" ]]; then echo "Cannot read key file: $KEYFILE" >&2; exit 1; fi
if [[ "$(stat -c %s "$KEYFILE")" -ne 32 ]]; then
  echo "Encryption key must be exactly 32 bytes." >&2; exit 1
fi
for tool in tpm2_pcrread tpm2_createpolicy tpm2_nvdefine tpm2_nvwrite tpm2_nvreadpublic; do
  command -v "$tool" >/dev/null || { echo "Install tpm2-tools first." >&2; exit 1; }
done
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
# The next boot must have the same firmware and Secure Boot PCR 7 state.
tpm2_pcrread -o "$TMP/pcr7.bin" sha256:7
test -s "$TMP/pcr7.bin"
tpm2_createpolicy --policy-pcr -l sha256:7 -f "$TMP/pcr7.bin" -L "$TMP/pcr7.policy"
test -s "$TMP/pcr7.policy"
if tpm2_nvreadpublic "$INDEX" >/dev/null 2>&1; then
  if [[ "$REPLACE" != "--replace" ]]; then
    echo "TPM NV index $INDEX exists; use --replace only for intentional re-keying." >&2
    exit 1
  fi
  tpm2_nvundefine -C o "$INDEX"
fi
tpm2_nvdefine -C o -s 32 -L "$TMP/pcr7.policy" -a "policyread|ownerwrite|no_da" "$INDEX"
tpm2_nvwrite -C o -i "$KEYFILE" "$INDEX"
tpm2_nvreadpublic "$INDEX"
echo "Nebulon TPM key provisioned at $INDEX under SHA-256 PCR 7 policy."
echo "Firmware/db changes require controlled re-provisioning."
