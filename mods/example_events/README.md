# example_events — второй пример мода «Глубины»

JSON + Lua мод, который показывает событие, предмет и рецепт:

- предмет `item:mod_signal_flare`;
- рецепт `recipe:mod_signal_flare` (электроника, кабель и батарея базы);
- событие `event:mod_signal_flare`;
- Lua-хуки `on_load`, `on_tick` и `on_event`.

Мод не пересекается с `example_crops`: у них разные id предметов, рецептов и
событий, поэтому база + оба мода грузятся одним проходом без дублей.

## Состав

```text
mods/example_events/
  mod.json                            # манифест: id, name, version
  scripts/init.lua                    # on_load + on_tick + on_event, без сети и ФС
  data/items/mod_signal_flare.json    # новый предмет
  data/recipes/mod_signal_flare.json  # новый рецепт
  data/events/mod_signal_flare.json   # новое событие
  README.md
```

`mod.json` содержит только обязательные поля манифеста (`id`, `name`,
`version`). Lua-вход не дублируется в манифесте: соглашение — файл
`scripts/init.lua` в каталоге мода, хост загружает его явно. `data/` повторяет
структуру базовой `data/`: `items/`, `recipes/`, `events/`.

## Установка

1. Скопируйте каталог в корень модов, который читает игра:

   ```text
   mods/example_events/
   ```

   Каталог без `mod.json` модом не считается и молча пропускается.

2. Загрузите базу и все моды одним проходом:

   ```cpp
   nd::RegistryStore store;
   nd::data::TagTable tags;
   const auto result = nd::modding::ModLoader::load_with_base(
       "data", "mods", store, tags);
   if (!result.ok()) {
     std::fprintf(stderr, "%s\n", result.format_errors().c_str());
   }
   ```

   `ModLoader` сам обходит `mods/*/mod.json`, сортирует моды по зависимостям и
   грузит их `data/` поверх базы. Дубликаты id и битый JSON дают ошибку, а
   `store`/`tags` при ошибке остаются прежними.

3. Подключите read-only view дефов и загрузите Lua-вход по соглашению
   `scripts/init.lua`:

   ```cpp
   nd::LuaModHost host;
   host.set_def_registry(store.view());
   host.load_mod("mods/example_events/scripts/init.lua");
   host.call_hook("on_tick", {nd::LuaValue{0.016}});
   host.call_hook("on_event", {nd::LuaValue{std::string("event:mod_signal_flare")}});
   ```

   Порядок важен: `on_load()` примера строгий и падает, если `defs` не
   подключён или `data/` мода не загружена. `load_mod()` вернёт `false`, а
   `last_error()` — точную причину. Путь к Lua-входу задаёт вызывающий код, а
   не `mod.json`.

## Хуки

`scripts/init.lua` определяет:

- `on_load()` — строгая проверка состояния: `defs.available()`, наличие
  `item:mod_signal_flare` и `event:mod_signal_flare`; при отсутствии —
  `error()`. Вызывается в конце чанка при загрузке;
- `on_tick(dt)` — тик симуляции, `dt` в секундах; без аргумента (`dt == nil`)
  ранний `return` (тик не учитывается), нечисловой `dt` — `error()`; проверка
  дефов здесь не дублируется;
- `on_event(name)` — событие истории, `name` — полный id события; печатает
  его в лог.

Хост регистрирует хуки `on_tick`, `on_build`, `on_attack`, `on_job`,
`on_event`, `on_ui_panel`, `on_worldgen`. `on_load` — обычная функция мода,
её вызывает сам `init.lua` (в контракте такого хука нет). Ошибка хука
логируется и не роняет симуляцию; превышение бюджета инструкций обрывает
вызов.

Мод не получает `io`, `os`, `package`, `debug`, `dofile`, `loadfile`,
`require` и `load` для байткода: файлы, процессы и сеть недоступны.

## Hot reload

Lua-хост помнит mtime исходника. Изменённый `scripts/init.lua`
перезагружается без рестарта и не затрагивает другие моды:

```cpp
const std::size_t reloaded = host.reload_changed(); // 0 или число модов
```

Новый чанк исполняется в свежем окружении до снятия старых ссылок: при
синтаксической ошибке прежняя версия мода остаётся рабочей, после успеха
хуки регистрируются заново — дублей нет. `host.reload_mod(path)` делает то же
принудительно. JSON-дефы (`data/`) перезагружаются повторным
`ModLoader::load_with_base` или `data::HotReloader`; изменения `scripts/`
к ним не относятся.
