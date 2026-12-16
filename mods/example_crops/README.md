# example_crops — пример мода «Глубины»

Минимальный JSON + Lua мод: добавляет предмет `item:mod_wheat_bread` и рецепт
`recipe:mod_wheat_bread`, а также реагирует на тик симуляции.

## Состав

```text
mods/example_crops/
  mod.json                        # манифест: id, name, version
  scripts/init.lua                # on_load + on_tick, без сети и доступа к ФС
  data/items/mod_wheat_bread.json # новый предмет
  data/recipes/mod_wheat_bread.json
  README.md
```

`mod.json` содержит только обязательные поля манифеста (`id`, `name`,
`version`). Lua-вход не дублируется в манифесте: соглашение — файл
`scripts/init.lua` в каталоге мода, хост загружает его явно. `data/` повторяет
структуру базовой `data/`: `items/`, `recipes/` и остальные 17 известных
каталогов DefLoader'а.

## Установка

1. Скопируйте каталог в корень модов, который читает игра:

   ```text
   mods/example_crops/
   ```

   Каталог без `mod.json` модом не считается и молча пропускается.

2. Загрузите базу и моды одним проходом:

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
   host.load_mod("mods/example_crops/scripts/init.lua");
   host.call_hook("on_tick", {nd::LuaValue{0.016}});
   ```

   Путь к Lua-входу задаёт вызывающий код, а не `mod.json`.

## Хуки

`scripts/init.lua` определяет:

- `on_load()` — сброс состояния; вызывается в конце чанка при загрузке.
  `defs` здесь необязателен: проверка наличия `item:mod_wheat_bread` мягкая
  (в отличие от строгого `on_load` в `example_events`);
- `on_tick(dt)` — один тик симуляции, `dt` в секундах (необязателен; без
  аргумента тик всё равно учитывается, нечисловой `dt` — `error()`).

Хост регистрирует хуки `on_tick`, `on_build`, `on_attack`, `on_job`,
`on_event`, `on_ui_panel`, `on_worldgen`. `on_load` — обычная функция мода,
её вызывает сам `init.lua` (в контракте такого хука нет). Ошибка хука
логируется и не роняет симуляцию; превышение бюджета инструкций обрывает
вызов.

Мод не получает `io`, `os`, `package`, `debug`, `dofile`, `loadfile`,
`require` и `load` для байткода: файлы, процессы и сеть недоступны.

## Hot reload

Lua-хост помнит mtime исходника. Изменённый `scripts/init.lua`
перезагружается без рестарта:

```cpp
const std::size_t reloaded = host.reload_changed(); // 0 или число модов
```

Новый чанк исполняется в свежем окружении до снятия старых ссылок: при
синтаксической ошибке прежняя версия мода остаётся рабочей, после успеха
хуки регистрируются заново — дублей нет. `host.reload_mod(path)` делает то же
принудительно.

JSON-дефы (`data/`) перезагружаются повторным `ModLoader::load_with_base` или
`data::HotReloader`; изменения `scripts/` к ним не относятся.
