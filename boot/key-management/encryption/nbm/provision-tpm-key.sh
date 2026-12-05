#!/usr/bin/env bash
# Provision Nebulon's boot encryption key into TPM NV, bound to current PCR 7.
# Run on the target machine after booting with UEFI Secure Boot enabled.
set -euo pipefail
INDEX="0x01800001"
COUNTER_INDEX="0x01800002"
KEYFILE="${1:-security/key-management/encryption/nbm/keys/encryption.key}"
REPLACE="${2:-}"
if [[ ! -r "$KEYFILE" ]]; then echo "Cannot read key file: $KEYFILE" >&2; exit 1; fi
# The repository stores the key in its 114-byte NBKM container, not as
# a naked 32-byte blob. Validate the container and extract only master_key.
if [[ "$(stat -c %s "$KEYFILE")" -ne 114 ]] ||
   [[ "$(head -c 4 "$KEYFILE")" != "NBKM" ]] ||
   [[ "$(od -An -tu2 -j 4 -N 2 "$KEYFILE" | tr -d ' ')" != "1" ]] ||
   [[ "$(od -An -tu2 -j 6 -N 2 "$KEYFILE" | tr -d ' ')" != "1" ]] ||
   [[ "$(od -An -tu2 -j 8 -N 2 "$KEYFILE" | tr -d ' ')" != "32" ]]; then
  echo "Invalid NBKM key container (expected NBKM v1 AES-256-GCM, 114 bytes)." >&2
  exit 1
fi
for tool in tpm2_pcrread tpm2_createpolicy tpm2_nvdefine tpm2_nvwrite tpm2_nvreadpublic tpm2_nvundefine tpm2_startauthsession tpm2_policypcr tpm2_nvincrement tpm2_flushcontext openssl; do
  command -v "$tool" >/dev/null || { echo "Required TPM/key utility missing: $tool" >&2; exit 1; }
done
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
dd if="$KEYFILE" of="$TMP/salt.bin" bs=1 skip=18 count=32 status=none
dd if="$KEYFILE" of="$TMP/master.key" bs=1 skip=50 count=32 status=none
test "$(stat -c %s "$TMP/master.key")" -eq 32
test "$(stat -c %s "$TMP/salt.bin")" -eq 32
cat "$TMP/master.key" "$TMP/salt.bin" > "$TMP/tpm-material.bin"
test "$(stat -c %s "$TMP/tpm-material.bin")" -eq 64
# Detect corrupted or mismatched key containers before writing TPM NV.
dd if="$KEYFILE" of="$TMP/key-id" bs=1 skip=10 count=8 status=none
openssl dgst -sha256 -binary "$TMP/master.key" | head -c 8 > "$TMP/actual-key-id"
cmp "$TMP/key-id" "$TMP/actual-key-id"
# The next boot must have the same firmware and Secure Boot PCR 7 state.
tpm2_pcrread -o "$TMP/pcr7.bin" sha256:7
test -s "$TMP/pcr7.bin"
tpm2_createpolicy --policy-pcr -l sha256:7 -f "$TMP/pcr7.bin" -L "$TMP/pcr7.policy"
test -s "$TMP/pcr7.policy"
KEY_INDEX_EXISTS=0
COUNTER_INDEX_EXISTS=0
tpm2_nvreadpublic "$INDEX" >/dev/null 2>&1 && KEY_INDEX_EXISTS=1 || true
tpm2_nvreadpublic "$COUNTER_INDEX" >/dev/null 2>&1 && COUNTER_INDEX_EXISTS=1 || true
if [[ "$KEY_INDEX_EXISTS" -eq 1 || "$COUNTER_INDEX_EXISTS" -eq 1 ]]; then
  if [[ "$REPLACE" != "--replace" ]]; then
    echo "TPM key or rollback index already exists; use --replace only for intentional full re-provisioning." >&2
    exit 1
  fi
  [[ "$KEY_INDEX_EXISTS" -eq 0 ]] || tpm2_nvundefine -C o "$INDEX"
  [[ "$COUNTER_INDEX_EXISTS" -eq 0 ]] || tpm2_nvundefine -C o "$COUNTER_INDEX"
fi
tpm2_nvdefine -C o -s 64 -L "$TMP/pcr7.policy" -a "policyread|ownerwrite|no_da" "$INDEX"
tpm2_nvwrite -C o -i "$TMP/tpm-material.bin" "$INDEX"
# TPM NV index type is encoded as nt=counter (not a bare counter attribute).
# The first NV_Increment sets TPMA_NV_WRITTEN; without it, NV_Read returns
# TPM_RC_NV_UNINITIALIZED (0x14A). Initialise through the same PCR7 policy
# as later firmware increments; do not add OWNERWRITE as a bypass.
tpm2_nvdefine -C o -s 8 -L "$TMP/pcr7.policy" -a "nt=counter|policyread|policywrite|no_da" "$COUNTER_INDEX"
tpm2_startauthsession --policy-session -S "$TMP/rollback.session"
tpm2_policypcr -S "$TMP/rollback.session" -l sha256:7 -f "$TMP/pcr7.bin"
tpm2_nvincrement -C "$COUNTER_INDEX" -P "session:$TMP/rollback.session" "$COUNTER_INDEX"
tpm2_flushcontext "$TMP/rollback.session"
tpm2_nvreadpublic "$INDEX"
tpm2_nvreadpublic "$COUNTER_INDEX"
echo "Nebulon TPM master key and matching HKDF salt provisioned at $INDEX."
echo "TPM anti-rollback counter provisioned at $COUNTER_INDEX under SHA-256 PCR 7 policy."
echo "Firmware/db changes require controlled re-provisioning."
