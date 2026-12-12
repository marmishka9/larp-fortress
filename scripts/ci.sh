#!/usr/bin/env bash
# Полный локальный CI: конфигурация, сборка, тесты, формат, данные.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

echo "== configure =="
cmake --preset debug

echo "== build =="
cmake --build build/debug -j

echo "== tests =="
ctest --test-dir build/debug --output-on-failure

echo "== data =="
if [[ -x scripts/validate-data.sh ]]; then
  scripts/validate-data.sh
fi

echo "== format =="
if command -v clang-format >/dev/null 2>&1; then
  found=0
  while IFS= read -r -d '' f; do
    found=1
    clang-format --dry-run --Werror "$f"
  done < <(find src include tests tools -type f \( -name '*.cpp' -o -name '*.hpp' \) -print0 2>/dev/null || true)
  if [[ "$found" -eq 0 ]]; then
    echo "(no C++ files yet)"
  fi
else
  echo "clang-format not installed, skipped"
fi

echo "== ok =="
