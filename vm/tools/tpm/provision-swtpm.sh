#!/usr/bin/env bash
# Provision the QEMU swtpm instance while OVMF is running and PCR 7 is measured.
# The RSA private key is generated inside the TPM and is never exported.
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)"
SOCKET="${NEB_TPM_SOCKET:-$ROOT/vm/runtime/swtpm.sock}"
OUT="${RUNNER_TEMP:-$ROOT/vm/runtime}"
PUBLIC_KEY="$OUT/device-public.pem"
POLICY="$OUT/device-pcr7.policy"
WORK="$(mktemp -d "$OUT/tpm-provision.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

[[ -S "$SOCKET" ]] || { echo "swtpm socket missing: $SOCKET" >&2; exit 2; }
mkdir -p "$OUT"
export TPM2TOOLS_TCTI="swtpm:path=$SOCKET"

for tool in tpm2_pcrread tpm2_startauthsession tpm2_policypcr \
            tpm2_getpolicydigest tpm2_flushcontext tpm2_createprimary \
            tpm2_create tpm2_load tpm2_evictcontrol tpm2_readpublic \
            tpm2_nvdefine tpm2_nvwrite openssl sha256sum xxd; do
  command -v "$tool" >/dev/null || { echo "missing TPM tool: $tool" >&2; exit 2; }
done

# PCR 7 must already reflect the OVMF firmware pass.
tpm2_pcrread sha256:7
tpm2_startauthsession --policy-session -S "$WORK/pcr7.session"
tpm2_policypcr -S "$WORK/pcr7.session" -l sha256:7
tpm2_getpolicydigest -S "$WORK/pcr7.session" -o "$POLICY"
tpm2_flushcontext "$WORK/pcr7.session"
[[ -s "$POLICY" ]] || { echo "failed to calculate PCR 7 policy" >&2; exit 1; }

# Create a TPM-generated RSA-3072 decryption key with the exact policy
# enforced by NebTpmUnwrapDeviceKey (PolicyPCR SHA256 PCR 7).
tpm2_createprimary -C o -G ecc -g sha256 -c "$WORK/primary.ctx"
tpm2_create -C "$WORK/primary.ctx" -G rsa3072 -g sha256 \
  -a "fixedtpm|fixedparent|sensitivedataorigin|adminwithpolicy|decrypt|noda" \
  -L "$POLICY" -u "$WORK/device.pub" -r "$WORK/device.priv"
tpm2_load -C "$WORK/primary.ctx" -u "$WORK/device.pub" \
  -r "$WORK/device.priv" -c "$WORK/device.ctx"
tpm2_evictcontrol -C o -c "$WORK/device.ctx" 0x81010002
tpm2_flushcontext "$WORK/device.ctx"
tpm2_flushcontext "$WORK/primary.ctx"

# Export only the public portion. NBDE's device ID is SHA-256(SPKI DER)[0:16].
tpm2_readpublic -c 0x81010002 -f pem -o "$PUBLIC_KEY"
openssl pkey -pubin -in "$PUBLIC_KEY" -outform DER \
  | sha256sum | awk '{print substr($1,1,32)}' | xxd -r -p > "$WORK/device-id.bin"
[[ "$(wc -c < "$WORK/device-id.bin")" -eq 16 ]] || {
  echo "invalid TPM device ID length"; exit 1;
}

# The bootloader uses PCR-7 policy sessions for this identity and counters.
# The device ID is owner-writable only during provisioning and policy-readable.
tpm2_nvdefine -C o -g sha256 -s 16 -a "ownerwrite|policyread" \
  -L "$POLICY" 0x01800007
tpm2_nvwrite -C o -i "$WORK/device-id.bin" 0x01800007

# Provision monotonic anti-rollback and boot-attempt counters expected by tpm.c.
for index in 0x01800002 0x01800003 0x01800004 0x01800005 0x01800006 0x01800008 0x01800009; do
  tpm2_nvdefine -C o -g sha256 -s 8 \
    -a "counter|policyread|policywrite" -L "$POLICY" "$index"
done

cp "$POLICY" "$OUT/device-pcr7.policy"
chmod 0644 "$PUBLIC_KEY" "$OUT/device-pcr7.policy"
echo "Provisioned TPM-resident RSA-3072 key at 0x81010002."
echo "Provisioned PCR7-protected device identity NV index 0x01800007."
echo "Provisioned seven PCR7-protected monotonic counters."
echo "Private key material was never exported."
