# Батч `m0-wave2`

## Цель

Параллельно: T0.6 (сборка + hello-world GDExtension) и T0.8 (контракты v0 +
JSON-схемы). Зоны не пересекаются: `CMakeLists.txt`/`cmake/**`/`src/main.cpp`/
`godot/**`/`third_party/**` против `include/contracts/**`/`data/schema/**`/
`data/materials/**`/`data/items/**`.

## Baseline

- Коммит: `ce50715` (spec v1 + review passes)
- Снимок: `$TMPDIR/neon-depths-baseline/m0-wave2`
- Маркер: `$TMPDIR/neon-depths-marker-m0-wave2`

## Задачи

| ID | Зона | Агент | Статус |
|---|---|---|---|
| T0.6 | CMake, cmake/**, src/main.cpp, godot/**, third_party/** | integrator | in_progress |
| T0.8 | include/contracts/**, data/schema/**, data/materials/**, data/items/** | architect | in_progress |

## Новые файлы, которых нет в baseline

- `include/contracts/*.hpp` (14)
- `data/schema/*.schema.json` (9)
- `cmake/**`, `CMakeLists.txt`, `CMakePresets.json`
- `src/main.cpp`, `godot/*.gdextension`, `godot/project.godot`, `godot/main.tscn`
- `third_party/**` (FetchContent/субмодуль)

## Проверки

- [ ] `cmake --preset debug && cmake --build build/debug -j`
- [ ] `cmake --build build/debug --target contracts`
- [ ] `/Applications/Godot.app/Contents/MacOS/Godot --headless --path godot --quit`
- [ ] 14 заголовков, 9 схем, `python3 -m json.tool`
- [ ] `scripts/zone-check.sh tasks/M0_agent_factory.yaml <baseline> T0.6`
- [ ] `scripts/zone-check.sh tasks/M0_agent_factory.yaml <baseline> T0.8`
- [ ] сборка полная, тесты (пока заглушки)

## Результат

T0.8: **done и проверено оркестратором** (агент не смог запустить shell из-за
permissions, но артефакты верифицированы):
- 14 заголовков компилируются `clang++ -std=c++20 -fsyntax-only`;
- `sizeof(Tile)=16`, `sizeof(ItemStack)=12`;
- 9 JSON-схем проходят meta-валидацию draft 2020-12;
- `steel.json`, `rifle_ak.json`, `ammo_762x39.json` валидируются схемами.

T0.6: ожидается отчёт интегратора; последний `godot.log` уже содержит
`[neon-depths] NeonDepths ready (GDExtension loaded)` без ERROR.

Заполняется после завершения обоих агентов и интеграции.
