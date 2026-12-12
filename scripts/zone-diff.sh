#!/usr/bin/env bash
# Атрибуция изменений после батча.
# Использование:
#   scripts/zone-diff.sh <batch-id> --mark   # поставить маркер перед батчем
#   scripts/zone-diff.sh <batch-id>          # показать изменения
set -euo pipefail

batch="${1:?usage: zone-diff.sh <batch-id> [--mark]}"
mode="${2:-show}"
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
base="${TMPDIR:-/tmp}/neon-depths-baseline/${batch}"
marker="${TMPDIR:-/tmp}/neon-depths-marker-${batch}"

cd "$root"

if [[ "$mode" == "--mark" ]]; then
  touch "$marker"
  echo "marker: $marker"
  exit 0
fi

if [[ ! -f "$marker" ]]; then
  echo "marker not found: $marker" >&2
  echo "run: scripts/zone-diff.sh $batch --mark  before the batch" >&2
  exit 1
fi
if [[ ! -d "$base" ]]; then
  echo "baseline not found: $base" >&2
  echo "run: scripts/baseline.sh $batch" >&2
  exit 1
fi

echo "== files newer than marker =="
newer=()
while IFS= read -r f; do
  newer+=("$f")
done < <(
  find . -type f -newer "$marker" \
    -not -path './.git/*' \
    -not -path './build/*' \
    -not -path './.godot/*' \
    -not -path './bench/results/*' \
    -not -name '.DS_Store' | sort
)
if [[ ${#newer[@]} -eq 0 ]]; then
  echo "(none)"
else
  printf '%s\n' "${newer[@]}"
fi

echo
echo "== git status =="
if git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
  git status --porcelain -uall
else
  echo "(not a git repo)"
fi

echo
echo "== deletions vs baseline =="
if command -v rsync >/dev/null 2>&1; then
  rsync -an --delete \
    --exclude='.git' --exclude='build' --exclude='.godot' \
    --exclude='bench/results' --exclude='.DS_Store' \
    "$base/" ./ | sed -n 's/^deleting //p' || true
else
  echo "(rsync not found)"
fi

echo
echo "== diffs vs baseline =="
for f in "${newer[@]}"; do
  rel="${f#./}"
  if [[ -f "$base/$rel" ]]; then
    diff -u "$base/$rel" "$rel" || true
  else
    diff -u /dev/null "$rel" || true
  fi
done
