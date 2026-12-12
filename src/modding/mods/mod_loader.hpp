#pragma once

// ---------------------------------------------------------------------------
// src/modding/mods/mod_loader.hpp — загрузчик JSON-модов (M10-MODS-01/02).
//
// Зона: src/modding/mods/** (AGENTS.md §2). Мод — каталог `mods/<id>/` с
// манифестом `mod.json` и необязательным `data/` в формате DefLoader'а.
//
// Конвейер:
//   1. `discover(mods_root)` обходит каталоги модов (по одному уровню), читает
//      `mod.json` через simdjson и собирает манифесты. Битый JSON, неверные
//      типы, отсутствующие поля и дубли id попадают в `errors`; каталог без
//      `mod.json` модом не считается и пропускается.
//   2. `resolve_order(mods)` — детерминированная топологическая сортировка:
//      среди готовых модов первым берётся тот, что раньше в порядке discover
//      (каталоги сортируются по имени). Неизвестная зависимость и цикл — ошибка.
//   3. `load_into(ordered, store, tags)` собирает `data/` всех модов в один
//      временный корень и грузит его DefLoader'ом.
//   4. `load_with_base(base, mods_root, store, tags, options)` делает то же,
//      но одним проходом добавляет к staging известные каталоги базы
//      (`materials`, `items`, ... 17 видов). Так моды грузятся поверх базы:
//      один вызов DefLoader, один finalize, без потери базовых дефов.
//
// DefLoader заменяет набор def'ов целиком, поэтому:
//   * target store/tags обязаны быть пустыми (иначе ошибка — иначе молча
//     потерялись бы базовые дефы);
//   * finalize выполняет сам DefLoader ровно один раз;
//   * ошибки DefLoader переписываются на `base:`/`mod:<id>:` + исходный путь.
//
// Почему общий корень, а не `DefLoader::load` на каждый мод: DefLoader
// публично умеет только заменить store/tags, а не дополнить их. Вызов на
// каждый мод подряд оставил бы def'ы только последнего мода. Общий staging-
// корень сохраняет порядок базы/модов и накапливает def'ы всех источников.
//
// Владение: результаты держат собственные строки; store/tags передаются
// вызывающим и меняются только при успешной загрузке.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "mod_manifest.hpp"

namespace nd {
class RegistryStore;
}

namespace nd::data {
class TagTable;
}

namespace nd::modding {

// Диагностическая запись. `mod` — id мода (или имя каталога, если манифест не
// прочитан), "base" для базы либо "mod:<id>" в load_with_base; `file` — путь
// относительно mods_root ("base/mod.json") или исходный файл
// ("items/steel.json" для базы, "data/items/x.json" для мода); `field` —
// поле ("id").
struct ModIssue {
  std::string mod;
  std::string file;
  std::string field;
  std::string message;

  // "mod:file:field: message" (пустые части пропускаются).
  [[nodiscard]] std::string format() const;
};

struct ModDiscoverResult {
  std::vector<ModManifest> mods; // в порядке discover (по имени каталога)
  std::vector<ModIssue> errors;

  [[nodiscard]] bool ok() const noexcept {
    return errors.empty();
  }
};

struct ModOrderResult {
  std::vector<ModManifest> ordered; // моды в порядке загрузки
  std::vector<std::string> order;   // их id в том же порядке
  std::vector<ModIssue> errors;

  [[nodiscard]] bool ok() const noexcept {
    return errors.empty();
  }
};

struct ModLoadResult {
  std::vector<std::string> order; // id в порядке загрузки
  std::size_t mods_loaded = 0;
  std::size_t data_dirs_loaded = 0; // существующих data/ дошло до DefLoader
  std::size_t defs_loaded = 0;      // сумма по видам, 0 при ошибке
  std::vector<ModIssue> errors;
  std::vector<ModIssue> warnings;

  [[nodiscard]] bool ok() const noexcept {
    return errors.empty();
  }

  // Первые `max` ошибок в виде "mod:file:field: message", по одной в строке.
  [[nodiscard]] std::string format_errors(std::size_t max = 8) const;
};

// Опции загрузки. Пробрасываются в DefLoader.
struct ModLoadOptions {
  // Неизвестная ссылка (например `body:` без плана) — ошибка, а не warning.
  bool fail_on_unresolved_reference = false;
};

class ModLoader {
public:
  // На уровне класса, как у DefLoader: короткое имя в объявлениях.
  using Options = ModLoadOptions;

  // Обходит `mods_root`. Отсутствующий каталог — штатное «модов нет».
  [[nodiscard]] static ModDiscoverResult discover(const std::filesystem::path& mods_root);

  // Топологическая сортировка по `dependencies`. Вход — результат discover.
  [[nodiscard]] static ModOrderResult resolve_order(const std::vector<ModManifest>& mods);

  // Грузит данные модов в порядке `ordered`. Предусловие: `store` и `tags`
  // пусты (финализированный непустой store и непустой tags отклоняются, чтобы
  // не потерять уже загруженные дефы).
  [[nodiscard]] static ModLoadResult load_into(const std::vector<ModManifest>& ordered,
                                               RegistryStore& store, data::TagTable& tags);

  // discover + resolve_order + load_into.
  [[nodiscard]] static ModLoadResult load_all(const std::filesystem::path& mods_root,
                                              RegistryStore& store, data::TagTable& tags);

  // База + моды одним проходом. `base_data_root` — корень `data/` игры
  // (каталоги `materials`, `items`, ...); пустой путь означает «без базы».
  // Непустой несуществующий корень — ошибка `base`. `mods_root` может
  // отсутствовать (тогда грузится только база). Ошибки DefLoader помечаются
  // `base`/`mod:<id>` и исходным путём файла.
  [[nodiscard]] static ModLoadResult load_with_base(const std::filesystem::path& base_data_root,
                                                    const std::filesystem::path& mods_root,
                                                    RegistryStore& store, data::TagTable& tags,
                                                    const Options& options = Options{});
};

} // namespace nd::modding
