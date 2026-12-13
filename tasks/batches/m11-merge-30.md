# Merge-wave 30+ параллельных задач

Итог серии волн 9–16 (пик 42 сессии, снижено до 18 после CMake-гонок).

## Результат

- **78/78 тестов** в Debug и ASan/UBSan.
- **302 дефа**, 19 JSON-схем, `data ok`.
- Godot headless: 0 ERROR; все 11 панелей открываются.
- Демо-проб 12000 тиков: pop=179, food=469/water=375, fed=531/watered=1025,
  power=5000/1200, mined=400, bars=400, wounded=3, deaths=2, animals=9,
  attacks=287, history=21, legends=7/6/1.

## Что чинилось после первой сборки

- `data_validate`: пустой набор больше не даёт `store-not-finalized`.
- `world_path`: кэш не инкрементировал size; region-коридор терял стартовый g.
- `world_radiation`: устаревший кэш мощности дозы.
- `save`: `Archive::bytes` через `resize+memcpy`; core в Debug собран `-O2`;
  cold 10 МБ ~1.1 мс; warm-бюджет зависит от аллокатора.
- ASan-бюджеты для items/render/save/worldgen_site.
- Удалены временные `manual_*`, `scratch_probe.cpp`, smoke-скрипты.

## Ограничения

- Сайт теперь с рельефом/биомами: витрина может требовать подстройки камеры.
- Часть новых модулей (food, events, justice, family, memorial, schedule,
  need-effects, weather, zones, items) пока library-only: не подключены к main.
- Save хранит мир + сторону витрины; полная сериализация новых модулей — отдельная задача.
