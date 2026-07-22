find $1 \( -type f -name "*.c" -o -type f -name "*.h" \) -print0 | while IFS= read -r -d '' f; do
  printf '\n===== FILE: %s =====\n' "$f"
  cat "$f"
done
