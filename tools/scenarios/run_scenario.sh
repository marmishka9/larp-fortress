#!/usr/bin/env bash
# Кросс-процессный golden-сценарий стека жителя (M46-TEST-01).
# Зона: tools/scenarios/** (tester). Не часть CMake.
#
# Один и тот же сид в двух разных процессах обязан дать одинаковый `hash=`.
# Внутрипроцессный детерминизм проверяет сам tests_sim_golden; этот скрипт
# ловит недетерминизм, который зависит от состояния процесса (адреса, порядок
# инициализации статиков, неинициализированная память).
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
build="${1:-build/debug}"
cd "$root"

bin="$build/bin/tests_sim_golden"
[[ -x "$bin" ]] || { echo "missing $bin" >&2; exit 1; }

echo "== sim golden cross-process determinism =="
args=(--workers=1 --fixed-rng --seed=7 --ticks=2400)
a="$("$bin" "${args[@]}")"
b="$("$bin" "${args[@]}")"
echo "$a"
[[ "$a" == "$b" ]] || { echo "scenario: different output for same seed" >&2; exit 1; }
hash_a="$(printf '%s\n' "$a" | sed -n 's/.*[[:space:]]hash=\([0-9a-f]*\).*/\1/p')"
hash_b="$(printf '%s\n' "$b" | sed -n 's/.*[[:space:]]hash=\([0-9a-f]*\).*/\1/p')"
[[ -n "$hash_a" && "$hash_a" == "$hash_b" ]] || { echo "scenario: hash mismatch" >&2; exit 1; }

echo "== sim scenario ok =="
