#!/usr/bin/env bash
# Provision independent PCR7-protected rollback counters.
# Boot encryption keys are device-bound NBDE keys and are never copied into NV.
set -euo pipefail

COUNTERS=(
  "0x01800002:NBM"
  "0x01800003:Stage-2"
  "0x01800004:NBT"
  "0x01800005:NCFG"
  "0x01800006:NBA"
  "0x0180000A:NKRN"
  "0x0180000B:NBDRV"
  "0x0180000C:TrustPolicy"
  "0x01800008:BootAttempts"
  "0x01800009:BootSuccesses"
)

for tool in tpm2_pcrread tpm2_createpolicy tpm2_nvdefine tpm2_nvreadpublic \
            tpm2_nvundefine tpm2_startauthsession tpm2_policypcr \
            tpm2_nvincrement tpm2_flushcontext; do
  command -v "$tool" >/dev/null || {
    echo "Required TPM utility missing: $tool" >&2
    exit 1
  }
done

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

tpm2_pcrread -o "$TMP/pcr7.bin" sha256:7
test -s "$TMP/pcr7.bin"
tpm2_createpolicy --policy-pcr -l sha256:7 -f "$TMP/pcr7.bin" -L "$TMP/pcr7.policy"
test -s "$TMP/pcr7.policy"

EXISTING=0
for entry in "${COUNTERS[@]}"; do
  idx="${entry%%:*}"
  tpm2_nvreadpublic "$idx" >/dev/null 2>&1 && EXISTING=1 || true
done

if [[ "$EXISTING" -eq 1 ]]; then
  echo "One or more Nebulon rollback counters already exist; refusing overwrite." >&2
  echo "Reset/re-provision them only through the documented recovery procedure." >&2
  exit 1
fi

for entry in "${COUNTERS[@]}"; do
  idx="${entry%%:*}"
  label="${entry#*:}"
  tpm2_nvdefine -C o -s 8 -L "$TMP/pcr7.policy" \
    -a "nt=counter|policyread|policywrite|no_da" "$idx"
  tpm2_startauthsession --policy-session -S "$TMP/rollback.session"
  tpm2_policypcr -S "$TMP/rollback.session" -l sha256:7 -f "$TMP/pcr7.bin"
  tpm2_nvincrement -C "$idx" -P "session:$TMP/rollback.session" "$idx"
  tpm2_flushcontext "$TMP/rollback.session"
  tpm2_nvreadpublic "$idx"
  echo "Provisioned independent $label rollback counter at $idx."
done

echo "All rollback counters are bound to the current SHA-256 PCR 7 state."
echo "No shared NBKM key was written to TPM NV."
echo "Counters: NBM 0x01800002, Stage-2 0x01800003, NBT 0x01800004, NCFG 0x01800005, NBA 0x01800006, BootAttempts 0x01800008, BootSuccesses 0x01800009."
echo "Firmware/db changes require controlled re-provisioning."
