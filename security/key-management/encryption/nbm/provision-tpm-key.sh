#!/usr/bin/env bash
# Provision independent PCR7-protected rollback counters.
# Legacy shared-NBKM provisioning remains an explicit compatibility mode only.
set -euo pipefail

KEY_INDEX="0x01800001"
COUNTERS=(
  "0x01800002:NBM"
  "0x01800003:Stage-2"
  "0x01800004:NBT"
  "0x01800005:NCFG"
  "0x01800006:NBA"
)

ROLLBACK_ONLY=0
if [[ "\${1:-}" == "--rollback-only" ]]; then
  ROLLBACK_ONLY=1
  KEYFILE=""
  REPLACE="\${2:-}"
else
  KEYFILE="\${1:-security/key-management/encryption/nbm/keys/encryption.key}"
  REPLACE="\${2:-}"
fi

if [[ "$ROLLBACK_ONLY" -eq 0 ]]; then
  if [[ ! -r "$KEYFILE" ]]; then
    echo "Cannot read key file: $KEYFILE" >&2
    exit 1
  fi
  if [[ "$(stat -c %s "$KEYFILE")" -ne 114 ]] ||
     [[ "$(head -c 4 "$KEYFILE")" != "NBKM" ]] ||
     [[ "$(od -An -tu2 -j 4 -N 2 "$KEYFILE" | tr -d ' ')" != "1" ]] ||
     [[ "$(od -An -tu2 -j 6 -N 2 "$KEYFILE" | tr -d ' ')" != "1" ]] ||
     [[ "$(od -An -tu2 -j 8 -N 2 "$KEYFILE" | tr -d ' ')" != "32" ]]; then
    echo "Invalid NBKM key container (expected NBKM v1 AES-256-GCM, 114 bytes)." >&2
    exit 1
  fi
fi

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

if [[ "$ROLLBACK_ONLY" -eq 0 ]]; then
  command -v openssl >/dev/null || {
    echo "Required utility missing: openssl" >&2
    exit 1
  }
  dd if="$KEYFILE" of="$TMP/salt.bin" bs=1 skip=18 count=32 status=none
  dd if="$KEYFILE" of="$TMP/master.key" bs=1 skip=50 count=32 status=none
  cat "$TMP/master.key" "$TMP/salt.bin" > "$TMP/tpm-material.bin"
  test "$(stat -c %s "$TMP/tpm-material.bin")" -eq 64
  dd if="$KEYFILE" of="$TMP/key-id" bs=1 skip=10 count=8 status=none
  openssl dgst -sha256 -binary "$TMP/master.key" | head -c 8 > "$TMP/actual-key-id"
  cmp "$TMP/key-id" "$TMP/actual-key-id"
fi

tpm2_pcrread -o "$TMP/pcr7.bin" sha256:7
test -s "$TMP/pcr7.bin"
tpm2_createpolicy --policy-pcr -l sha256:7 -f "$TMP/pcr7.bin" -L "$TMP/pcr7.policy"
test -s "$TMP/pcr7.policy"

EXISTING=0
if [[ "$ROLLBACK_ONLY" -eq 0 ]]; then
  tpm2_nvreadpublic "$KEY_INDEX" >/dev/null 2>&1 && EXISTING=1 || true
fi
for entry in "\${COUNTERS[@]}"; do
  idx="\${entry%%:*}"
  tpm2_nvreadpublic "$idx" >/dev/null 2>&1 && EXISTING=1 || true
done

if [[ "$EXISTING" -eq 1 ]]; then
  if [[ "$REPLACE" != "--replace" ]]; then
    echo "One or more Nebulon TPM indices already exist; use --replace only for intentional full re-provisioning." >&2
    exit 1
  fi
  if [[ "$ROLLBACK_ONLY" -eq 0 ]]; then
    tpm2_nvreadpublic "$KEY_INDEX" >/dev/null 2>&1 &&
      tpm2_nvundefine -C o "$KEY_INDEX" || true
  fi
  for entry in "\${COUNTERS[@]}"; do
    idx="\${entry%%:*}"
    tpm2_nvreadpublic "$idx" >/dev/null 2>&1 &&
      tpm2_nvundefine -C o "$idx" || true
  done
fi

if [[ "$ROLLBACK_ONLY" -eq 0 ]]; then
  tpm2_nvdefine -C o -s 64 -L "$TMP/pcr7.policy" \
    -a "policyread|ownerwrite|no_da" "$KEY_INDEX"
  tpm2_nvwrite -C o -i "$TMP/tpm-material.bin" "$KEY_INDEX"
fi

for entry in "\${COUNTERS[@]}"; do
  idx="\${entry%%:*}"
  label="\${entry#*:}"
  tpm2_nvdefine -C o -s 8 -L "$TMP/pcr7.policy" \
    -a "nt=counter|policyread|policywrite|no_da" "$idx"
  tpm2_startauthsession --policy-session -S "$TMP/rollback.session"
  tpm2_policypcr -S "$TMP/rollback.session" -l sha256:7 -f "$TMP/pcr7.bin"
  tpm2_nvincrement -C "$idx" -P "session:$TMP/rollback.session" "$idx"
  tpm2_flushcontext "$TMP/rollback.session"
  tpm2_nvreadpublic "$idx"
  echo "Provisioned independent $label rollback counter at $idx."
done

if [[ "$ROLLBACK_ONLY" -eq 0 ]]; then
  tpm2_nvreadpublic "$KEY_INDEX"
  echo "Legacy shared encryption material provisioned at $KEY_INDEX under PCR 7 policy."
else
  echo "Rollback counters provisioned without copying a shared NBKM key into TPM NV."
fi
echo "Counters: NBM 0x01800002, Stage-2 0x01800003, NBT 0x01800004, NCFG 0x01800005, NBA 0x01800006."
echo "Firmware/db changes require controlled re-provisioning."
