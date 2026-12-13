#pragma once

// ---------------------------------------------------------------------------
// src/data/loc/locale_table.hpp — локализация ru/en (задача M2-LOC-01).
//
// Зона: src/data/loc/** (AGENTS.md §2).
//
// Формат файлов (locales/<code>.json) — плоский объект «ключ: текст»:
//
//   { "ui.save": "Сохранить", "event.raid": "Рейд" }
//
// Правила:
//   * ключ — строка локализации (`name_key`/`desc_key` дефов, ключи UI);
//   * текст — UTF-8, переносится в таблицу байт-в-байт;
//   * `tr(key)` ищет ключ в активной локали, затем в fallback-локали ("en"),
//     затем возвращает сам ключ (missing key -> key);
//   * `tr(key, args)` дополнительно подставляет `{name}` из переданных пар.
//     Аргумент без пары остаётся в тексте как есть (`{name}`), лишние пары
//     игнорируются.
//   * Множественные формы (M2-LOC-02) — соглашение над ключами, без изменения
//     API LocaleTable: вариант хранится как `key.one` / `key.few` / `key.many`
//     / `key.other`. `trn(table, key, count)` выбирает форму по CLDR-правилам
//     активной локали (ru: 1/21 -> one, 2..4/22 -> few, 5..20 -> many; en:
//     1 -> one, иначе other), ищет её в активной локали, затем в fallback, затем
//     берёт базовый `key`, затем возвращает сам `key`. `trn_text` — вариант без
//     форматирования, `trn` дополнительно подставляет `{count}` (и args).
//
// Ошибки загрузки не бросаются исключениями: путь/код возвращаются в
// `LoadResult::error`. Исключения возможны только от `std::bad_alloc` при
// собственном выделении памяти; парсинг simdjson идёт через error_code.
//
// Владение: строки таблицы живут внутри LocaleTable. `tr(key)` возвращает
// заимствованный view, годный до следующей загрузки этой локали. `tr(key,
// args)` возвращает собственную строку. Таблица — граница загрузки/UI, в
// горячем пути используют уже разрешённый текст.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nd {

// Fallback-локаль: используется, если ключа нет в активной локали. Фиксирована
// (ru/en, см. docs/ARCHITECTURE.md §13).
inline constexpr std::string_view kFallbackLocale = "en";

// Пара «имя подстановки — значение» для `tr(key, args)`. Хранит view: значения
// должны жить на время вызова.
struct LocaleArg {
  std::string_view name;
  std::string_view value;
};

// CLDR-категории множественного числа для целых count. Для русского это
// one/few/many, для английского one/other; дробные формы не используются.
enum class PluralCategory : std::uint8_t {
  One = 0,
  Few = 1,
  Many = 2,
  Other = 3,
};

// Категория для целого `count` в локали `locale` (по первичному коду; сейчас
// распознаётся "ru", всё остальное считается английским). Чистая функция.
PluralCategory plural_category(std::string_view locale, std::uint64_t count) noexcept;

// Суффикс ключа варианта: "one" / "few" / "many" / "other".
std::string_view plural_suffix(PluralCategory category) noexcept;

class LocaleTable {
public:
  // Итог загрузки. `loaded == true` — таблица (или одна локаль) заменена.
  // `error` пуст при успехе; иначе содержит путь и причину.
  struct LoadResult {
    bool loaded = false;
    std::string error;

    explicit operator bool() const noexcept {
      return error.empty();
    }
  };

  LocaleTable() = default;

  // Загружает одну локаль из файла и заменяет её содержимое при успехе.
  // При ошибке ранее загруженные данные этой локали сохраняются.
  LoadResult load_file(std::string_view code, const std::filesystem::path& path);

  // Загружает все `*.json` каталога (код локали = имя файла без расширения).
  // Замена атомарна: при ошибке любого файла таблица не меняется.
  LoadResult load_directory(const std::filesystem::path& directory);

  bool has_locale(std::string_view code) const;

  // Число ключей в локали; 0, если локаль не загружена.
  std::size_t size(std::string_view code) const;

  // Ключи локали в лексикографическом порядке (для валидации полноты набора).
  std::vector<std::string> keys(std::string_view code) const;

  // Коды загруженных локалей в лексикографическом порядке.
  std::vector<std::string> locales() const;

  // Делает локаль активной. Неизвестная локаль возвращает false и не меняет
  // активную (fallback "en" продолжает работать).
  bool set_locale(std::string_view code);

  const std::string& locale() const noexcept {
    return active_;
  }

  // true, если ключ разрешается в активной или fallback-локали.
  bool has(std::string_view key) const noexcept;

  // Разрешение ключа без форматирования. Возвращает view на текст или на сам
  // `key`, если ключа нет ни в активной, ни в fallback-локали.
  std::string_view tr(std::string_view key) const noexcept;

  // Форматирование: подстановка `{name}` из args. Отсутствующий аргумент
  // остаётся плейсхолдером. Возвращает собственную строку.
  std::string tr(std::string_view key, std::span<const LocaleArg> args) const;
  std::string tr(std::string_view key, std::initializer_list<LocaleArg> args) const;

  // Чистая функция подстановки: ищет `{name}` (полное совпадение имени),
  // неподставленные/незакрытые плейсхолдеры копирует как есть.
  static std::string format(std::string_view text, std::span<const LocaleArg> args);

private:
  using Texts = std::map<std::string, std::string, std::less<>>;
  using Locales = std::map<std::string, Texts, std::less<>>;

  // Парсит файл во временную таблицу `out`; таблица объекта не меняется.
  LoadResult load_file_into(std::string_view code, const std::filesystem::path& path,
                            Locales& out) const;

  const Texts* find_texts(std::string_view code) const noexcept;
  std::string_view resolve(std::string_view key) const noexcept;

  Locales locales_;
  std::string active_{kFallbackLocale};
};

// --- Множественные формы (M2-LOC-02) -------------------------------------
//
// Свободные функции, а не методы LocaleTable: API класса из M2-LOC-01 не
// меняется, новые вызовы аддитивны. `key` — базовый ключ без суффикса формы.

// Выбирает текст формы для `count` без форматирования. Возвращает view на текст
// в таблице либо на сам `key`, если ни формы, ни базового ключа нет.
std::string_view trn_text(const LocaleTable& table, std::string_view key, std::uint64_t count);

// Как `trn_text`, но форматирует результат: `{count}` подставляется числом,
// явный аргумент `count` в `args` имеет приоритет; прочие args подставляются
// как в `LocaleTable::format`. Возвращает собственную строку.
std::string trn(const LocaleTable& table, std::string_view key, std::uint64_t count,
                std::span<const LocaleArg> args = {});
std::string trn(const LocaleTable& table, std::string_view key, std::uint64_t count,
                std::initializer_list<LocaleArg> args);

} // namespace nd
