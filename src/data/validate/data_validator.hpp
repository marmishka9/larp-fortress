#pragma once

// ---------------------------------------------------------------------------
// src/data/validate/data_validator.hpp — ссылочная целостность и reachability
// (M2-VAL-01).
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
// Владение: RegistryStore/TagTable передаются вызывающим и не копируются;
// отчёт владеет строками. Валидатор не хранит состояния между вызовами.
// ---------------------------------------------------------------------------

#include <cstddef>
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

// Одна диагностическая запись. `file` — путь относительно data_root через
// прямой слэш ("items/brick.json"); `field` — путь поля в JSON
// ("inputs[0].def"), пустой для ошибки всего дефа. `key` — полный ключ дефа
// ("item:brick") для корреляции с source map и отчётами.
struct ValidationIssue {
  std::string file;
  std::string field;
  std::string message;
  std::string key;

  // "file:field: message" (или "file: message" без поля).
  [[nodiscard]] std::string format() const;
};

struct ValidationReport {
  std::vector<ValidationIssue> errors;
  std::vector<ValidationIssue> warnings;
  std::vector<std::string> orphans; // недостижимые item-ключи, по возрастанию
  std::size_t defs_checked = 0;

  [[nodiscard]] bool ok() const noexcept {
    return errors.empty();
  }

  // Первые `max` записей в виде "file:field: message", по одной в строке.
  [[nodiscard]] std::string format_errors(std::size_t max = 8) const;
  [[nodiscard]] std::string format_warnings(std::size_t max = 8) const;
};

// key -> относительный путь файла. Строится validate_data() до валидации,
// чтобы DataValidator мог указать файл для дефа, у которого есть только key.
using ValidationSources = std::map<std::string, std::string, std::less<>>;

class DataValidator {
public:
  // Проверяет уже загруженный набор. Store должен быть finalized(), иначе
  // view() пуст и validator сообщит об этом одной ошибкой.
  [[nodiscard]] ValidationReport validate(const RegistryStore& store, const TagTable& tags,
                                          const ValidationSources& sources = {}) const;
};

// Полный конвейер: data_root -> DefLoader -> карта файлов -> проверка.
// При ошибке загрузки возвращает их в report.errors (defs_checked = 0).
[[nodiscard]] ValidationReport validate_data(const std::filesystem::path& data_root);

} // namespace data
} // namespace nd
