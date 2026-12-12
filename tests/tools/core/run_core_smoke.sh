#!/usr/bin/env bash
# Смоук ядра M1: интеграция + golden-детерминизм + опциональные санитайзеры.
# Зона: tests/tools/core/** (tester). Не часть CMake.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
build="${1:-build/tasks/M1-TESTS-01}"
cd "$root"

echo "== core integration =="
ctest --test-dir "$build" -R '^core_integration$' --output-on-failure

echo "== golden determinism =="
bin="$build/bin/tests_core_golden"
[[ -x "$bin" ]] || { echo "missing $bin" >&2; exit 1; }
a="$("$bin" --workers=1 --fixed-rng --seed=7 --ticks=1200 --entities=1000)"
b="$("$bin" --workers=1 --fixed-rng --seed=7 --ticks=1200 --entities=1000)"
echo "$a"
[[ "$a" == "$b" ]] || { echo "golden: different output for same seed" >&2; exit 1; }
hash_a="$(printf '%s\n' "$a" | sed -n 's/.*hash=\([0-9a-f]*\).*/\1/p')"
hash_b="$(printf '%s\n' "$b" | sed -n 's/.*hash=\([0-9a-f]*\).*/\1/p')"
[[ -n "$hash_a" && "$hash_a" == "$hash_b" ]] || { echo "golden: hash mismatch" >&2; exit 1; }

echo "== core smoke ok =="
