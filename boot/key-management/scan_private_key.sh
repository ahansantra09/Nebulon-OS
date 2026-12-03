#!/usr/bin/env bash
# Scan generated boot build directories for accidentally copied key files
# and PEM private-key material. This does not replace secret-management
# review or detection of arbitrary embedded binary secrets.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BOOT_ROOT="$ROOT/boot"
mapfile -d '' BUILD_DIRS < <(find "$BOOT_ROOT" -type d -name build -prune -print0)

if (("${#BUILD_DIRS[@]}" == 0)); then
    echo "No boot build directories exist; nothing to scan."
    exit 0
fi

failed=0
for dir in "${BUILD_DIRS[@]}"; do
    while IFS= read -r -d '' file; do
        echo "FAIL: possible key file in build output: ${file#"$ROOT"/}"
        failed=1
    done < <(find "$dir" -type f \\( -name '*.priv.pem' -o -name '*.key' -o -name '*.p12' -o -name '*.pfx' -o -name 'id_rsa' -o -name 'id_ed25519' \\) -print0)

    while IFS= read -r -d '' file; do
        if grep -aIlE -- '-----BEGIN ([A-Z0-9]+ )*PRIVATE KEY-----' "$file" >/dev/null; then
            echo "FAIL: PEM private-key material found in build output: ${file#"$ROOT"/}"
            failed=1
        fi
    done < <(find "$dir" -type f -print0)
done

if ((failed)); then
    echo "Private-key scan failed."
    exit 1
fi

echo "PASS: no key files or PEM private-key blocks found in boot build outputs."
