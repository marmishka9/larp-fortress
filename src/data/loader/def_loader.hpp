#pragma once

// ---------------------------------------------------------------------------
// src/data/loader/def_loader.hpp — загрузчик JSON-дефов (M2-LOAD-01).
//
// Зона: src/data/loader/** (AGENTS.md §2). DefLoader читает data/<dir>/*.json
// (simdjson), собирает дефы в новый RegistryStore и интернирует теги в новый
// TagTable, затем `finalize()` и отдаёт borrowed view.
//
// Модель:
//   * каталог -> DefKind: materials/Material, items/Item, recipes/Recipe,
//     machines/Machine, creatures/Creature, bodies/BodyPlan, factions/Faction,
//     conditions/Condition, thoughts/Thought, skills/Skill, fluids/Fluid,
//     gases/Gas, tools/Tool, events/Event, syndromes/Syndrome,
//     interactions/Interaction, plants/Plant;
//   * неизвестные каталоги (включая data/schema) игнорируются;
//   * проход 1 читает только `schema_version` и `id`, ловит битый JSON,
//     отсутствующий/чужой id, дубликаты и неверную версию схемы;
//   * по id строится тот же DefId, который назначит RegistryStore::finalize
//     (сортировка по полному ключу, id = индекс + 1), поэтому ссылки
//     (`body:`, `skill:`, `item:`, ...) разрешаются в процессе сборки def'а.
//     Неизвестная ссылка -> warning (или error при
//     `Options::fail_on_unresolved_reference`), id = 0;
//   * проход 2 парсит дефы в staging. Существующий store/tags не меняются,
//     пока весь набор не загружен успешно: на ошибке остаются прежними.
//
// Владение: store и tags передаются вызывающим и заменяются только при
// успехе. DefLoader не хранит состояния и потокобезопасен, если вызывающий не
// делит store/tags между потоками.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "contracts/data.hpp"

namespace nd {

class RegistryStore;

namespace data {

class TagTable;

// Одна диагностическая запись. `file` — путь относительно data_root через
// прямой слэш ("materials/steel.json"); `field` — путь поля ("phases.solid",
// "inputs[0].count"), пустой для ошибки всего файла.
struct LoadIssue {
  std::string file;
  std::string field;
  std::string message;

  // "file:field: message" (или "file: message" без поля).
  [[nodiscard]] std::string format() const;
};

struct LoadResult {
  std::size_t files_seen = 0;   // *.json в известных каталогах (до ошибок)
  std::size_t files_loaded = 0; // файлов принято в итоговый набор
  std::size_t defs_loaded = 0;  // сумма by_kind
  std::array<std::size_t, static_cast<std::size_t>(DefKind::Count)> by_kind{};
  std::vector<LoadIssue> errors;
  std::vector<LoadIssue> warnings;
  double elapsed_ms = 0.0;

  [[nodiscard]] bool ok() const noexcept {
    return errors.empty();
  }

  [[nodiscard]] std::size_t count(DefKind kind) const noexcept {
    return is_valid_def_kind(kind) ? by_kind[static_cast<std::size_t>(kind)] : 0;
  }

  // Первые `max` ошибок в виде "file:field: message", по одной в строке.
  [[nodiscard]] std::string format_errors(std::size_t max = 8) const;
};

struct DefLoadOptions {
  // Неизвестная ссылка (например `body:` для ещё не написанного плана)
  // становится ошибкой, а не предупреждением. По умолчанию false: строгую
  // проверку ссылок делает M2-VAL-01, загрузчик лишь разрешает известные.
  bool fail_on_unresolved_reference = false;
};

class DefLoader {
public:
  // На уровне namespace, а не внутри DefLoader: NSDMI вложенного класса не
  // должен участвовать в default argument объявления (clang это отвергает).
  using Options = DefLoadOptions;

  DefLoader() = default;

  // Загружает набор из `data_root`. При успехе `store` и `tags` заменяются
  // новым набором (старый освобождается); при ошибке не меняются.
  [[nodiscard]] LoadResult load(const std::filesystem::path& data_root, RegistryStore& store,
                                TagTable& tags,
                                const DefLoadOptions& options = DefLoadOptions{}) const;
};

} // namespace data
} // namespace nd
