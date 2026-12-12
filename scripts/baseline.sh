#!/usr/bin/env bash
# Снимок состояния перед батчем.
# Использование: scripts/baseline.sh <batch-id>
set -euo pipefail

batch="${1:?usage: baseline.sh <batch-id>}"
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
dest="${TMPDIR:-/tmp}/neon-depths-baseline/${batch}"

rm -rf "$dest"
mkdir -p "$dest"
cd "$root"

rsync -a \
  --exclude='.git' \
  --exclude='build' \
  --exclude='.godot' \
  --exclude='bench/results' \
  --exclude='.DS_Store' \
  ./ "$dest/"

{
  echo "batch: $batch"
  echo "created: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "root: $root"
  if git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    echo "commit: $(git rev-parse HEAD 2>/dev/null || echo none)"
    echo "dirty: $(git status --porcelain | wc -l | tr -d ' ')"
  else
    echo "commit: none"
  fi
} > "$dest/.baseline-meta"

echo "$dest"
