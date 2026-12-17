#!/usr/bin/env bash
# Verify the deployed NBDE package can be unwrapped by the same TPM identity.
set -euo pipefail

MANIFEST="${1:?usage: verify-nbde-package.sh <manifest-dir> <policy-digest>}"
EXPECTED_POLICY="${2:?missing expected PCR7 policy digest}"
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)"
SOCKET="${NEB_TPM_SOCKET:-$ROOT/vm/runtime/swtpm.sock}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
export TPM2TOOLS_TCTI="swtpm:path=$SOCKET"

[[ -S "$SOCKET" ]] || { echo "swtpm socket unavailable" >&2; exit 2; }
[[ -s "$EXPECTED_POLICY" ]] || { echo "PCR7 policy digest missing" >&2; exit 2; }
for tool in tpm2_startauthsession tpm2_policypcr tpm2_getpolicydigest tpm2_rsadecrypt; do
  command -v "$tool" >/dev/null || { echo "missing TPM tool: $tool" >&2; exit 2; }
done

tpm2_startauthsession --policy-session -S "$WORK/session.ctx"
tpm2_policypcr -S "$WORK/session.ctx" -l sha256:7
tpm2_getpolicydigest -S "$WORK/session.ctx" -o "$WORK/current.policy"
cmp -s "$EXPECTED_POLICY" "$WORK/current.policy" || {
  echo "PCR 7 policy changed between installation and boot" >&2
  exit 1
}

shopt -s nullglob
packages=("$MANIFEST"/*.nbm)
(("${#packages[@]}" > 0)) || { echo "no packaged NBM files found" >&2; exit 1; }
for package in "${packages[@]}"; do
  wrapped="$WORK/wrapped.bin"
  plaintext="$WORK/unwrapped.nbkm"
  dd if="$package" of="$wrapped" bs=1 skip=64 count=384 status=none
  [[ "$(wc -c < "$wrapped")" -eq 384 ]] || {
    echo "truncated NBDE wrapped key: $package" >&2; exit 1;
  }
  tpm2_rsadecrypt -c 0x81010002 -p "session:$WORK/session.ctx" \
    -s oaep -l sha256 -o "$plaintext" "$wrapped"
  [[ "$(wc -c < "$plaintext")" -eq 114 ]] || {
    echo "TPM returned an invalid NBKM keyfile length for $package" >&2; exit 1;
  }
  [[ "$(head -c 4 "$plaintext")" == "NBKM" ]] || {
    echo "TPM plaintext is not an NBKM keyfile: $package" >&2; exit 1;
  }
  echo "TPM successfully unwrapped packaged NBM key: $(basename "$package")"
  rm -f "$plaintext" "$wrapped"
done
tpm2_flushcontext "$WORK/session.ctx"
echo "PCR7 policy and all packaged NBM DEKs verified by the persistent vTPM."
