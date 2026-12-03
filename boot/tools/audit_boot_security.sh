#!/usr/bin/env bash
#
# Nebulon boot security audit.
# Reports paths and generic findings only; never prints key contents.
#
set -uo pipefail

ROOT="$(git rev-parse --show-toplevel 2>/dev/null)" || {
    echo "ERROR: run this audit inside a Git working tree." >&2
    exit 2
}
cd "$ROOT"

failed=0
echo "Nebulon boot security audit"
echo "Scope: boot/ current tree and reachable Git history"

# Fixed-string matching avoids regex edge cases around PEM delimiters.
private_markers=(
    '-----BEGIN PRIVATE KEY-----'
    '-----BEGIN RSA PRIVATE KEY-----'
    '-----BEGIN EC PRIVATE KEY-----'
    '-----BEGIN OPENSSH PRIVATE KEY-----'
    '-----BEGIN DSA PRIVATE KEY-----'
    '-----BEGIN PGP PRIVATE KEY BLOCK-----'
    '-----BEGIN ENCRYPTED PRIVATE KEY-----'
)

current_matches=""
for marker in "${private_markers[@]}"; do
    matches="$(git grep -I -l -F -- "$marker" HEAD -- boot 2>/dev/null || true)"
    if [[ -n "$matches" ]]; then
        current_matches+="$matches"$'\n'
    fi
done
current_matches="$(printf '%s' "$current_matches" | sed '/^$/d' | sort -u)"
if [[ -n "$current_matches" ]]; then
    echo "FAIL: private-key material markers found in current boot files:"
    printf '%s\n' "$current_matches" | sed 's/^/  - /'
    failed=1
else
    echo "PASS: no PEM/PGP private-key markers in current boot files."
fi

# Catch key files by filename, including binary encryption keys.
key_paths="$(git ls-files boot | grep -Ei '(^|/)([^/]*\.priv\.pem|[^/]*private[^/]*|encryption\.key)$' || true)"
if [[ -n "$key_paths" ]]; then
    echo "FAIL: sensitive-looking key files are tracked:"
    printf '%s\n' "$key_paths" | sed 's/^/  - /'
    failed=1
else
    echo "PASS: no private/encryption key filenames are tracked."
fi

# Match actual embedded master-key declarations, not harmless references.
embedded_matches="$(git grep -I -l -E 'neb_master_key[[:space:]]*\[[[:space:]]*32[[:space:]]*\][[:space:]]*=' HEAD -- 'boot/*.c' 'boot/*.h' 'boot/**/*.c' 'boot/**/*.h' 2>/dev/null || true)"
if [[ -n "$embedded_matches" ]]; then
    echo "FAIL: embedded encryption master-key declarations found:"
    printf '%s\n' "$embedded_matches" | sed 's/^/  - /'
    failed=1
else
    echo "PASS: no configured embedded master-key declarations in boot sources."
fi

# Search all reachable commits. Keep matched secret lines out of logs.
history_found=0
if git log --all --format= -p -- boot 2>/dev/null | grep -Fq -e '-----BEGIN PRIVATE KEY-----' -e '-----BEGIN RSA PRIVATE KEY-----' -e '-----BEGIN EC PRIVATE KEY-----' -e '-----BEGIN OPENSSH PRIVATE KEY-----' -e '-----BEGIN DSA PRIVATE KEY-----' -e '-----BEGIN PGP PRIVATE KEY BLOCK-----' -e '-----BEGIN ENCRYPTED PRIVATE KEY-----'; then
    history_found=1
fi
if [[ "$history_found" -eq 1 ]]; then
    echo "FAIL: private-key markers exist in reachable boot Git history."
    failed=1
else
    echo "PASS: no PEM/PGP private-key markers detected in reachable boot history."
fi

if [[ "$failed" -ne 0 ]]; then
    echo "RESULT: FAIL — findings require key rotation and secure key migration."
    exit 1
fi

echo "RESULT: PASS — no configured boot secret indicators detected."
