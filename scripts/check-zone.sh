#!/usr/bin/env bash
# Проверка одной зоны: сборка цели + тесты по regex.
# Использование: scripts/check-zone.sh <cmake-target> [ctest-regex] [build-dir]
set -euo pipefail

target="${1:?usage: check-zone.sh <cmake-target> [ctest-regex] [build-dir]}"
regex="${2:-.}"
builddir="${3:-build/debug}"
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

cd "$root"

cmake --build "$builddir" --target "$target"
ctest --test-dir "$builddir" -R "$regex" --output-on-failure
