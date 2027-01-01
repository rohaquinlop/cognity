#!/usr/bin/env bash
# Verify that every literal path entry of docs_only() in ci.yml exists.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"
pattern=$(
  awk '
    /docs_only\(\)/ { in_fn = 1; next }
    in_fn && /case "\$1" in/ { next }
    in_fn && /^[[:space:]]*[A-Za-z0-9._*|\/-]+\)[[:space:]]*$/ {
      line = $0
      sub(/^[[:space:]]*/, "", line)
      sub(/\).*$/, "", line)
      print line
      exit
    }
  ' "$root/.github/workflows/ci.yml"
)

if [ -z "$pattern" ]; then
  echo "docs_only() pattern not found in .github/workflows/ci.yml" >&2
  exit 1
fi

status=0
IFS='|' read -ra paths <<< "$pattern"
for path in "${paths[@]}"; do
  case "$path" in
    *'*'*) continue ;;
  esac
  if [ ! -e "$root/$path" ]; then
    echo "docs_only path does not exist: $path" >&2
    status=1
  fi
done
exit "$status"
