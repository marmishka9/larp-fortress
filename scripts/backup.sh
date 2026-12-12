#!/usr/bin/env bash
# Резервная копия рабочего дерева без .git/build/.reference/bench-results.
# Использование: scripts/backup.sh [target-dir]
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
dest="${1:-${NEON_BACKUP_DIR:-$HOME/Projects/neon-depths-backups}}"
ts="$(date +%Y%m%d-%H%M%S)"
mkdir -p "$dest"
out="$dest/neon-depths-$ts.tar.gz"

cd "$root"
tar \
  --exclude='./.git' \
  --exclude='./build' \
  --exclude='./.reference' \
  --exclude='./bench/results' \
  -czf "$out" .

echo "$out"
