#!/usr/bin/env bash
# Provision the QEMU swtpm instance while OVMF is running and PCR 7 is measured.
# The RSA private key is generated inside the TPM and is never exported.
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)"
SOCKET="${NEB_TPM_SOCKET:-$ROOT/vm/runtime/swtpm.sock}"
OUT="${RUNNER_TEMP:-$ROOT/vm/runtime}"
PUBLIC_KEY="$OUT/device-public.pem"
POLICY="$OUT/device-pcr7.policy"
mkdir -p "$OUT"
WORK="$(mktemp -d "$OUT/tpm-provision.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

[[ -S "$SOCKET" ]] || { echo "swtpm socket missing: $SOCKET" >&2; exit 2; }
export TPM2TOOLS_TCTI="swtpm:path=$SOCKET"

for tool in tpm2_pcrread tpm2_startauthsession tpm2_policypcr \
            tpm2_getpolicydigest tpm2_flushcontext tpm2_createprimary \
            tpm2_create tpm2_load tpm2_evictcontrol tpm2_readpublic \
            tpm2_nvdefine tpm2_nvwrite tpm2_nvincrement tpm2_nvread openssl sha256sum xxd; do
  command -v "$tool" >/dev/null || { echo "missing TPM tool: $tool" >&2; exit 2; }
done

# PCR 7 must already reflect the OVMF firmware pass.
tpm2_pcrread sha256:7
tpm2_startauthsession --policy-session -S "$WORK/pcr7.session"
tpm2_policypcr -S "$WORK/pcr7.session" -l sha256:7
tpm2_getpolicydigest -S "$WORK/pcr7.session" -o "$POLICY"
tpm2_flushcontext "$WORK/pcr7.session"
[[ -s "$POLICY" ]] || { echo "failed to calculate PCR 7 policy" >&2; exit 1; }

# Create the RSA-3072 device key directly as a policy-bound primary.
# This avoids allocating a second transient object for TPM2_Load.
tpm2_createprimary -C o -G rsa3072 -g sha256 \
  -a "fixedtpm|fixedparent|sensitivedataorigin|adminwithpolicy|decrypt|noda" \
  -L "$POLICY" -c "$WORK/device.ctx"
# EvictControl consumes the transient context while making the object
# persistent. Do not pass the now-stale context file to FlushContext.
tpm2_evictcontrol -C o -c "$WORK/device.ctx" 0x81010002

# Export only the public portion. NBDE's device ID is SHA-256(SPKI DER)[0:16].
tpm2_readpublic -c 0x81010002 -f pem -o "$PUBLIC_KEY"
openssl pkey -pubin -in "$PUBLIC_KEY" -outform DER \
  | sha256sum | awk '{print substr($1,1,32)}' | xxd -r -p > "$WORK/device-id.bin"
[[ "$(wc -c < "$WORK/device-id.bin")" -eq 16 ]] || {
  echo "invalid TPM device ID length"; exit 1;
}

# The 16-byte public-key ID is split across two PCR7-protected NV
# indices. OVMF's TCG2 path handles 8-byte NV_Read responses reliably.
dd if="$WORK/device-id.bin" of="$WORK/device-id-low.bin" bs=1 count=8 status=none
dd if="$WORK/device-id.bin" of="$WORK/device-id-high.bin" bs=1 skip=8 count=8 status=none
for index in 0x01800007 0x0180000D; do
  tpm2_nvdefine -C o -g sha256 -s 8 -a "ownerwrite|policyread" \
    -L "$POLICY" "$index"
done
tpm2_nvwrite -C o -i "$WORK/device-id-low.bin" 0x01800007
tpm2_nvwrite -C o -i "$WORK/device-id-high.bin" 0x0180000D
# Record the exact public areas and PCR value used by the independent
# readback sessions so a policy mismatch is diagnosable from CI logs.
tpm2_nvreadpublic 0x01800007
tpm2_nvreadpublic 0x0180000D
tpm2_pcrread sha256:7

# Verify each half with a fresh PCR7 policy session.
for index in 0x01800007 0x0180000D; do
  session="$WORK/device-id-read-$index.session"
  tpm2_startauthsession --policy-session -S "$session"
  tpm2_policypcr -S "$session" -l sha256:7
  if [[ "$index" == "0x01800007" ]]; then
    tpm2_nvread -C "$index" -P "session:$session" "$index" \
      -s 8 -o "$WORK/device-id-low-read.bin"
  else
    tpm2_nvread -C "$index" -P "session:$session" "$index" \
      -s 8 -o "$WORK/device-id-high-read.bin"
  fi
  tpm2_flushcontext "$session"
done
cmp -s "$WORK/device-id-low.bin" "$WORK/device-id-low-read.bin" &&
cmp -s "$WORK/device-id-high.bin" "$WORK/device-id-high-read.bin" || {
  echo "PCR7-authorized device-ID NV readback mismatch" >&2
  exit 1
}

# Provision monotonic anti-rollback and boot-attempt counters expected by tpm.c.
# NV counter is a TPMA_NV type (nt=counter), not a standalone attribute.
for index in 0x01800002 0x01800003 0x01800004 0x01800005 0x01800006 0x01800008 0x01800009 0x0180000A 0x0180000B 0x0180000C; do
  tpm2_nvdefine -C o -g sha256 -s 8 \
    -a "nt=counter|policyread|policywrite" -L "$POLICY" "$index"

  # A newly-defined TPM NV counter is not readable until its first
  # NV_Increment. Seed it to 1 under the same PCR-7 policy used at boot.
  # tpm2_nvincrement's -P option carries the authorization session;
  # -S is only an auxiliary session and is not sufficient here.
  session="$WORK/counter-$index.session"
  tpm2_startauthsession --policy-session -S "$session"
  tpm2_policypcr -S "$session" -l sha256:7
  tpm2_nvincrement -C "$index" -P "session:$session" "$index"
  tpm2_flushcontext "$session"

  # Verify that the counter is initialized and readable with the same policy.
  session="$WORK/read-$index.session"
  tpm2_startauthsession --policy-session -S "$session"
  tpm2_policypcr -S "$session" -l sha256:7
  tpm2_nvread -C "$index" -P "session:$session" "$index" \
    -s 8 -o "$WORK/counter-$index.bin"
  tpm2_flushcontext "$session"
  [[ "$(wc -c < "$WORK/counter-$index.bin")" -eq 8 ]] || {
    echo "counter $index did not return an 8-byte value" >&2
    exit 1
  }
  printf 'Initialized PCR7-protected NV counter %s to ' "$index"
  od -An -tu8 -N8 --endian=big "$WORK/counter-$index.bin"
done

chmod 0644 "$PUBLIC_KEY" "$POLICY"
echo "Provisioned TPM-resident RSA-3072 key at 0x81010002."
echo "Provisioned PCR7-protected device identity NV index 0x01800007."
echo "Provisioned seven PCR7-protected monotonic counters."
echo "Private key material was never exported."
