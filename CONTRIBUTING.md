# Contributing to LARP Fortress

Спасибо, что зашли. Репозиторий открыт: форкайте, экспериментируйте, присылайте
PR. Единственные жёсткие правила — не ломать чужие зоны, не коммитить секреты и
не отключать тесты, чтобы «стало зелёным».

## Быстрый старт

```bash
cmake --preset debug
cmake --build build/debug -j 4
ctest --test-dir build/debug --output-on-failure
```

Полный гейт:

```bash
PATH="$TMPDIR/nd-venv/bin:$PATH" ./scripts/ci.sh
bash scripts/validate-tasks.sh --strict
```

Требуются CMake 3.28+, Ninja, C++20-компилятор (Clang/GCC), Python 3 и Godot
4.7.2 для UI-проверок.

## Зоны

Каждый модуль владеет своей зоной (`AGENTS.md` §2). Не правьте `src/main.cpp`,
общие CMake-файлы, `include/contracts/**`, `data/schema/**` и чужие модули без
отдельной задачи/PR. Если нужен новый контракт — сначала issue/ADR.

## Pull requests

1. Один PR — одна тема.
2. Добавьте/обновите тесты; новые механики — с acceptance.
3. Прогоните сборку, ctest и `clang-format`.
4. Не коммитьте секреты, сохранения, логи и бинарники.
5. Опишите, что изменилось, как проверить и какие ограничения остались.

CI на GitHub Actions должен быть зелёным. Если падает по инфраструктуре —
напишите в PR, не отключайте проверку.

## Контент

Новые предметы/растения/рецепты/существа — `data/**` по схемам
`data/schema/**`; локализация — `locales/ru.json` и `locales/en.json`
синхронно. Все defs должны быть reachable (`validate-data.sh`, 0 warnings/orphans).

## Лицензия

Отправляя PR, вы соглашаетесь, что ваш вклад распространяется под MIT
(`LICENSE`).
