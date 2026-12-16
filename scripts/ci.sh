#!/usr/bin/env bash
# Полный локальный CI: конфигурация, сборка, тесты, схемы, Godot, формат,
# clang-tidy, ASan. Это тот же набор, что требуют M0-гейт и AGENTS.md §7.
#
# Переменные окружения (явные переключатели, не «молчаливые skip»):
#   NEON_SKIP_GODOT=1  — не запускать scripts/check-godot.sh (нет Godot в env)
#   NEON_SKIP_ASAN=1   — не собирать asan-пресет (в CI есть отдельная джоба)
#   GODOT_BIN=...      — путь к бинарнику Godot для check-godot.sh
#
# Отсутствие jsonschema/compile_commands.json — ошибка, а не skip: гейт должен
# быть воспроизводимым, а не зелёным по умолчанию.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

step() { printf '\n== %s ==\n' "$*"; }

step "configure (debug)"
cmake --preset debug

step "build (debug)"
cmake --build build/debug -j

step "tests (debug)"
ctest --test-dir build/debug --output-on-failure

step "scenario"
bash tools/scenarios/run_scenario.sh

# Контракты и EnTT без Godot: ровно та конфигурация, что у кодеров в
# build/tasks/<id> (scripts/configure-task.sh). Ловит случайную зависимость
# модуля от godot-cpp.
step "no-godot gate"
cmake --preset nogodot
cmake --build build/nogodot -j

step "json schemas"
python3 scripts/validate-schemas.py

step "data"
if [[ -x scripts/validate-data.sh ]]; then
  scripts/validate-data.sh
fi

step "tasks"
if [[ -x scripts/validate-tasks.sh ]]; then
  scripts/validate-tasks.sh
fi

step "godot"
if [[ -n "${NEON_SKIP_GODOT:-}" ]]; then
  echo "NEON_SKIP_GODOT=1 — проверка Godot пропущена явно"
else
  scripts/check-godot.sh
  selftest_script="godot/ui/selftest_panels.gd"
  if [[ ! -f "$selftest_script" ]]; then
    echo "check-godot: нет $selftest_script — headless-самопроверка UI недоступна" >&2
    exit 1
  fi
  godot_bin="${GODOT_BIN:-godot}"
  if ! command -v "$godot_bin" >/dev/null 2>&1; then
    echo "check-godot: Godot не найден: '${godot_bin}'" >&2
    exit 1
  fi
  selftest_log="$(mktemp "${TMPDIR:-/tmp}/neon-selftest.XXXXXX")"
  set +e
  "$godot_bin" --headless --path godot -s res://ui/selftest_panels.gd \
    >"$selftest_log" 2>&1
  selftest_status=$?
  set -e
  cat "$selftest_log"
  if [[ "$selftest_status" -ne 0 ]]; then
    echo "selftest_panels: Godot завершился с кодом ${selftest_status}" >&2
    rm -f "$selftest_log"
    exit 1
  fi
  if grep -q 'SELFTEST FAIL' "$selftest_log" || grep -q 'SCRIPT ERROR' "$selftest_log"; then
    echo "selftest_panels: есть SELFTEST FAIL/SCRIPT ERROR — см. лог выше" >&2
    rm -f "$selftest_log"
    exit 1
  fi
  if ! grep -q 'SELFTEST OK' "$selftest_log"; then
    echo "selftest_panels: в логе нет 'SELFTEST OK' — самопроверка не выполнилась" >&2
    rm -f "$selftest_log"
    exit 1
  fi
  rm -f "$selftest_log"
fi

step "format"
if command -v clang-format >/dev/null 2>&1; then
  found=0
  while IFS= read -r -d '' f; do
    found=1
    clang-format --dry-run --Werror -style=file "$f"
  done < <(find src include tests tools -type f \( -name '*.cpp' -o -name '*.hpp' \) -print0 2>/dev/null || true)
  if [[ "$found" -eq 0 ]]; then
    echo "(no C++ files yet)"
  fi
else
  echo "clang-format not installed, skipped"
fi

step "clang-tidy"
if command -v clang-tidy >/dev/null 2>&1; then
  if [[ ! -f build/debug/compile_commands.json ]]; then
    echo "build/debug/compile_commands.json не найден — configure не отработал?" >&2
    exit 1
  fi
  found=0
  while IFS= read -r -d '' f; do
    found=1
    clang-tidy -p build/debug "$f"
  done < <(find src -type f -name '*.cpp' -print0 2>/dev/null || true)
  if [[ "$found" -eq 0 ]]; then
    echo "(no C++ sources yet)"
  fi
else
  echo "clang-tidy not installed, skipped"
fi

step "asan"
if [[ -n "${NEON_SKIP_ASAN:-}" ]]; then
  echo "NEON_SKIP_ASAN=1 — ASan/UBSan пропущен явно"
elif cmake --list-presets 2>/dev/null | grep -q '"asan"'; then
  cmake --preset asan
  cmake --build build/asan -j
  ctest --test-dir build/asan --output-on-failure
else
  echo "asan preset is missing" >&2
  exit 1
fi

step "ok"
