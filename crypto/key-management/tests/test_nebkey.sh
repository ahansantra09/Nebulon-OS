#!/usr/bin/env bash
set -euo pipefail
BIN="${1:?nebkey executable required}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

"$BIN" help >/dev/null
for role in stage2 nbm nbt ncfg nba nbdrv nkrn; do
  "$BIN" signing generate "$role" "$TMP/$role"
  test -s "$TMP/$role.priv.pem"
  test -s "$TMP/$role.pub.pem"
  test "$(stat -c '%a' "$TMP/$role.priv.pem")" = 600
  openssl pkey -in "$TMP/$role.priv.pem" -check -noout >/dev/null
  openssl pkey -pubin -in "$TMP/$role.pub.pem" -pubcheck -noout >/dev/null
  before="$(sha256sum "$TMP/$role.priv.pem")"
  if "$BIN" signing generate "$role" "$TMP/$role" >/dev/null 2>&1; then
    echo "nebkey unexpectedly overwrote $role identity" >&2
    exit 1
  fi
  test "$before" = "$(sha256sum "$TMP/$role.priv.pem")"
done

"$BIN" encryption nbkm-generate "$TMP/artifact.nbkm"
test "$(stat -c '%s' "$TMP/artifact.nbkm")" = 114
test "$(stat -c '%a' "$TMP/artifact.nbkm")" = 600
before="$(sha256sum "$TMP/artifact.nbkm")"
if "$BIN" encryption nbkm-generate "$TMP/artifact.nbkm" >/dev/null 2>&1; then
  echo "nebkey unexpectedly overwrote NBKM key material" >&2
  exit 1
fi
test "$before" = "$(sha256sum "$TMP/artifact.nbkm")"
echo "PASS: universal signing and per-artifact NBKM key generation"
