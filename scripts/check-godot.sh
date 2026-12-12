#!/usr/bin/env bash
# Проверка загрузки GDExtension в headless Godot.
#
# Использование:
#   scripts/check-godot.sh            # бинарник из $GODOT_BIN или `godot`
#   GODOT_BIN=/path/to/godot scripts/check-godot.sh
#
# Успех: exit 0, в логе есть строка «NeonDepths ready» (её печатает
# src/main.cpp из _ready) и нет ни одной строки с ERROR.
# Иначе: exit 1 с диагностикой (код возврата Godot, отсутствие маркера,
# найденные ERROR-строки).
#
# Требует собранную библиотеку: она регистрируется CMake-целью
# `<target>_godot_registry`, которая пишет godot/.godot/extension_list.cfg.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

godot_bin="${GODOT_BIN:-godot}"

if ! command -v "$godot_bin" >/dev/null 2>&1; then
  echo "check-godot: Godot не найден: '${godot_bin}'" >&2
  echo "  задайте GODOT_BIN=/path/to/godot или добавьте godot в PATH" >&2
  exit 1
fi

if [[ ! -f godot/neon_depths.gdextension ]]; then
  echo "check-godot: нет godot/neon_depths.gdextension — проверьте рабочую папку" >&2
  exit 1
fi

log="$(mktemp "${TMPDIR:-/tmp}/neon-godot.XXXXXX")"
trap 'rm -f "$log"' EXIT

set +e
"$godot_bin" --headless --path godot --quit >"$log" 2>&1
status=$?
set -e

cat "$log"

if [[ "$status" -ne 0 ]]; then
  echo "check-godot: Godot завершился с кодом ${status}" >&2
  exit 1
fi

if ! grep -q 'NeonDepths ready' "$log"; then
  echo "check-godot: в логе нет строки 'NeonDepths ready' — GDExtension не загрузился" >&2
  echo "  проверьте: godot/.godot/extension_list.cfg и godot/bin/" >&2
  exit 1
fi

if grep -n 'ERROR' "$log"; then
  echo "check-godot: в логе есть ERROR — см. строки выше" >&2
  exit 1
fi

echo "check-godot: ok"
