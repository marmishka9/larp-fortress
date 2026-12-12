#!/usr/bin/env bash
# Configure изолированного каталога под задачу M1+.
#
# Использование:
#   scripts/configure-task.sh <task-id>
#
# Зачем: кодеры проверяют зону целью `cmake --build <build> --target <module>`.
# Без configure такого каталога цель не существует («no such target»), а
# обычный configure тянет godot-cpp, который задачам модулей не нужен.
#
# Каталог задачи: build/tasks/<task-id> (AGENTS.md §4: каждый кодер собирает
# в своём каталоге). Godot и tools отключены: контракты + EnTT + модули.
# Общий build/debug — только у интегратора и CI.
set -euo pipefail

task="${1:?usage: configure-task.sh <task-id>}"
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

builddir="build/tasks/${task}"

echo "== configure ${builddir} =="
cmake -S . -B "$builddir" -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DNEON_BUILD_GODOT=OFF \
  -DNEON_BUILD_TOOLS=OFF

cat <<EOF

== цели ${builddir} ==
Собирать: cmake --build ${builddir} --target <module>
EOF

# `--target help` (Ninja) печатает «<target>: phony» по одной цели на строку.
# Отфильтровываем служебные цели и подкаталоги CMake-сервисов. Список нужен
# кодеру, чтобы увидеть имя своей цели и не угадывать.
cmake --build "$builddir" --target help |
  sed -n 's/: phony$//p' |
  grep -Ev '(^|/)(test|edit_cache|rebuild_cache|all|clean|help|install|depend|list_install_components|package|package_source)$' |
  grep -Ev '\.(a|lib|so|dylib|dll|exe|o|obj)$' |
  sort -u
