#pragma once

// ---------------------------------------------------------------------------
// src/data/validate/data_validator.hpp — ссылочная целостность, reachability
// и диагностика (M2-VAL-01, M2-VAL-02).
//
// Зона: src/data/validate/** (AGENTS.md §2). Валидатор работает поверх уже
// загруженного RegistryStore и проверяет:
//   * все DefId-ссылки между дефами: material/item/recipe/machine/creature/
//     body/skill/fluid/gas/tool/faction/condition/syndrome/interaction/plant;
//     recipe inputs/outputs -> item/material/fluid/gas; machine build_cost/
//     skills; creature body/attacks; faction currencies/equipment/sites;
//   * weapon.ammo — строковая ссылка вида "item:..." (legacy "ammo:..." тоже
//     принимается);
//   * каждый recipe с machine_tags обслуживается хотя бы одним machine,
//     чей recipe_tags содержит требуемые теги;
//   * reachability: от сырья (все material/fluid/gas и предметы с тегом
//     tag:raw/tag:debug) замыкание рецептов; недостижимые предметы попадают
//     в warnings и в `orphans`.
//
// `validate_data(data_root)` — полный конвейер: загрузка DefLoader, карта
// key -> файл, проверка. Ошибки ссылок от загрузчика («unknown reference»)
// переносятся в errors, поэтому висячая ссылка всегда имеет файл и поле.
//
// M2-VAL-02: каждая запись несёт стабильный `ValidationCode` (kebab-case имя,
// см. validation_code_name()), а отчёт умеет сводку по категориям
// (categories()) и однострочную сводку (format_summary()).
//
// Владение: RegistryStore/TagTable передаются вызывающим и не копируются;
// отчёт владеет строками. Валидатор не хранит состояния между вызовами.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "contracts/data.hpp"

namespace nd {

class RegistryStore;

namespace data {

class TagTable;

// Стабильный код диагностики. Имена (validation_code_name) — часть
// диагностического контракта: по ним фильтруют логи, сводки и тесты, поэтому
// существующие коды не переименовываются. Новые добавляются перед Count.
enum class ValidationCode : std::uint8_t {
  LoadError,            // "load-error" — ошибка загрузчика (JSON, id, версия)
  LoadWarning,          // "load-warning" — прочее предупреждение загрузчика
  UnresolvedReference,  // "unresolved-reference" — висячая или неразрешённая ссылка
  InvalidReference,     // "invalid-reference" — ссылка не того namespace
  SelfReference,        // "self-reference" — деф ссылается сам на себя
  UnknownBodyPart,      // "unknown-body-part" — parent/selector не объявлен
  RecipeWithoutMachine, // "recipe-without-machine" — machine_tags без станка
  InvalidSize,          // "invalid-size" — неположительный размер
  InvalidCapacity,      // "invalid-capacity" — отрицательная ёмкость
  InvalidSite,          // "invalid-site" — site id 0
  InvalidLocation,      // "invalid-location" — location id 0
  UnreachableItem,      // "unreachable-item" — предмет недостижим из сырья
  StoreNotFinalized,    // "store-not-finalized" — validate() до finalize()
  Count,                // не код, а граница/«не задан»
};

// Kebab-case имя кода ("unresolved-reference"). Для Count/неизвестного
// значения — "unknown"; строка живёт статически, владение не переходит.
[[nodiscard]] constexpr const char* validation_code_name(ValidationCode code) noexcept {
  switch (code) {
  case ValidationCode::LoadError:
    return "load-error";
  case ValidationCode::LoadWarning:
    return "load-warning";
  case ValidationCode::UnresolvedReference:
    return "unresolved-reference";
  case ValidationCode::InvalidReference:
    return "invalid-reference";
  case ValidationCode::SelfReference:
    return "self-reference";
  case ValidationCode::UnknownBodyPart:
    return "unknown-body-part";
  case ValidationCode::RecipeWithoutMachine:
    return "recipe-without-machine";
  case ValidationCode::InvalidSize:
    return "invalid-size";
  case ValidationCode::InvalidCapacity:
    return "invalid-capacity";
  case ValidationCode::InvalidSite:
    return "invalid-site";
  case ValidationCode::InvalidLocation:
    return "invalid-location";
  case ValidationCode::UnreachableItem:
    return "unreachable-item";
  case ValidationCode::StoreNotFinalized:
    return "store-not-finalized";
  case ValidationCode::Count:
    break;
  }
  return "unknown";
}

// Одна диагностическая запись. `code` — стабильный код категории; `file` —
// путь относительно data_root через прямой слэш ("items/brick.json");
// `field` — путь поля в JSON ("inputs[0].def"), пустой для ошибки всего дефа;
// `key` — полный ключ дефа ("item:brick") для корреляции с source map.
struct ValidationIssue {
  ValidationCode code = ValidationCode::Count;
  std::string file;
  std::string field;
  std::string message;
  std::string key;

  // "file:field: [code] message" (без поля — "file: [code] message").
  [[nodiscard]] std::string format() const;
};

// Сводка по одной категории: сколько записей попало в errors и warnings.
struct ValidationCategory {
  ValidationCode code = ValidationCode::Count;
  std::size_t errors = 0;
  std::size_t warnings = 0;

  [[nodiscard]] std::size_t total() const noexcept {
    return errors + warnings;
  }
};

struct ValidationReport {
  std::vector<ValidationIssue> errors;
  std::vector<ValidationIssue> warnings;
  std::vector<std::string> orphans; // недостижимые item-ключи, по возрастанию
  std::size_t defs_checked = 0;
  // Время полного конвейера validate_data(), мс. У ручного validate() — 0.
  double elapsed_ms = 0.0;

  [[nodiscard]] bool ok() const noexcept {
    return errors.empty();
  }

  // Непустые категории в порядке объявления ValidationCode.
  [[nodiscard]] std::vector<ValidationCategory> categories() const;

  // Однострочная сводка: "defs: N, errors: E, warnings: W (code=E+W, ...),
  // orphans: O, X ms". Категории — только непустые, стабильный порядок.
  [[nodiscard]] std::string format_summary() const;

  // Первые `max` записей в виде "file:field: [code] message", по одной в строке.
  [[nodiscard]] std::string format_errors(std::size_t max = 8) const;
  [[nodiscard]] std::string format_warnings(std::size_t max = 8) const;
};

// key -> относительный путь файла. Строится validate_data() до валидации,
// чтобы DataValidator мог указать файл для дефа, у которого есть только key.
using ValidationSources = std::map<std::string, std::string, std::less<>>;

class DataValidator {
public:
  // Проверяет уже загруженный набор. Store должен быть finalized(), иначе
  // view() пуст и validator сообщит об этом одной ошибкой. Пустой набор
  // обрабатывает validate_data(): у пустого RegistryStore нет версии, потому
  // что finalize() на нём — no-op (версия создаётся первым add_*()).
  [[nodiscard]] ValidationReport validate(const RegistryStore& store, const TagTable& tags,
                                          const ValidationSources& sources = {}) const;
};

// Полный конвейер: data_root -> DefLoader -> карта файлов -> проверка.
// При ошибке загрузки возвращает их в report.errors (defs_checked = 0).
[[nodiscard]] ValidationReport validate_data(const std::filesystem::path& data_root);

} // namespace data
} // namespace nd
