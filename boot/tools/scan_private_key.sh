#!/usr/bin/env bash
#
# Nebulon boot security scanner.
# Scans the current boot tree and all reachable Git history without printing
# secret contents. It reports paths and a generic failure reason only.
#
set -uo pipefail

ROOT="$(git rev-parse --show-toplevel 2>/dev/null)" || {
    echo "ERROR: run this scanner inside a Git working tree." >&2
    exit 2
}
cd "$ROOT"

failed=0
pem_pattern='-----BEGIN (RSA |EC |OPENSSH |DSA |ENCRYPTED )?PRIVATE KEY-----|-----BEGIN PRIVATE KEY-----|-----BEGIN PGP PRIVATE KEY BLOCK-----'

echo "Nebulon boot security scan"
echo "Scope: boot/ current tree and reachable Git history"

# 1. Current tracked boot files containing recognizable private-key blocks.
current_matches="$(git grep -I -l -E "$pem_pattern" HEAD -- boot 2>/dev/null || true)"
if [[ -n "$current_matches" ]]; then
    echo "FAIL: private-key material markers found in current boot files:"
    printf '%s\n' "$current_matches" | sed 's/^/  - /'
    failed=1
else
    echo "PASS: no PEM/PGP private-key markers in current boot files."
fi

# 2. Sensitive-looking key filenames, including binary key files that a text
#    scan cannot safely inspect.
key_paths="$(git ls-files boot | grep -Ei '(^|/)([^/]*\.priv\.pem|[^/]*private[^/]*|encryption\.key)$' || true)"
if [[ -n "$key_paths" ]]; then
    echo "FAIL: sensitive-looking key files are tracked:"
    printf '%s\n' "$key_paths" | sed 's/^/  - /'
    failed=1
else
    echo "PASS: no private/encryption key filenames are tracked."
fi

# 3. Known embedded-secret indicators in current boot sources.
embedded_matches="$(git grep -I -l -E 'neb_master_key|PRIVATE_KEY_BYTES|BOOT_ENCRYPTION_MASTER_KEY' HEAD -- 'boot/*.c' 'boot/*.h' 'boot/**/*.c' 'boot/**/*.h' 2>/dev/null || true)"
if [[ -n "$embedded_matches" ]]; then
    echo "FAIL: embedded-secret indicators found in boot source files:"
    printf '%s\n' "$embedded_matches" | sed 's/^/  - /'
    failed=1
else
    echo "PASS: no known embedded-secret indicators in boot source files."
fi

# 4. Reachable history. Do not print matched diff lines because they may
#    contain secret material; only report that historical exposure exists.
if git log --all --format= -p -- boot 2>/dev/null | grep -Eq '^[+-]-----BEGIN (RSA |EC |OPENSSH |DSA |ENCRYPTED )?PRIVATE KEY-----|^[+-]-----BEGIN PRIVATE KEY-----|^[+-]-----BEGIN PGP PRIVATE KEY BLOCK-----'; then
    echo "FAIL: private-key markers exist in reachable boot Git history."
    failed=1
else
    echo "PASS: no PEM/PGP private-key markers detected in reachable boot history."
fi

if [[ "$failed" -ne 0 ]]; then
    echo "RESULT: FAIL — remove/rotate exposed secrets and rerun the scan."
    exit 1
fi

echo "RESULT: PASS — no configured boot secret indicators detected."
