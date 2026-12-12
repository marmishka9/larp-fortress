#!/usr/bin/env bash
# Запуск бенчмарк-сцены.
# Использование: scripts/bench.sh <scene> [доп. аргументы]
set -euo pipefail

scene="${1:?usage: bench.sh <scene> [args...]}"
shift || true
builddir="${BUILD_DIR:-build/debug}"
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
bin="$root/$builddir/bin/bench"

if [[ ! -x "$bin" ]]; then
  echo "bench binary not found: $bin" >&2
  echo "build it: cmake --build $builddir --target bench" >&2
  exit 1
fi

exec "$bin" --scene "$scene" "$@"
