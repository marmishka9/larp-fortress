#include "locale_table.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <simdjson.h>

namespace nd {
namespace {

std::string join_error(const std::filesystem::path& path, std::string_view message) {
  std::string text = path.string();
  text += ": ";
  text.append(message);
  return text;
}

} // namespace

LocaleTable::LoadResult LocaleTable::load_file(std::string_view code,
                                               const std::filesystem::path& path) {
  // Копия ради атомарности: при ошибке парсинга текущая локаль не портится.
  Locales next = locales_;
  const LoadResult result = load_file_into(code, path, next);
  if (result.loaded && result.error.empty()) {
    locales_ = std::move(next);
  }
  return result;
}

LocaleTable::LoadResult LocaleTable::load_directory(const std::filesystem::path& directory) {
  LoadResult result;

  std::error_code ec;
  const bool is_directory = std::filesystem::is_directory(directory, ec);
  if (ec || !is_directory) {
    result.error = join_error(directory, "locale directory not found");
    return result;
  }

  std::vector<std::filesystem::path> files;
  std::filesystem::directory_iterator iterator(directory, ec);
  if (ec) {
    result.error = join_error(directory, "cannot read locale directory");
    return result;
  }
  for (const std::filesystem::directory_entry& entry : iterator) {
    std::error_code entry_error;
    if (!entry.is_regular_file(entry_error) || entry_error) {
      continue;
    }
    if (entry.path().extension() == ".json") {
      files.push_back(entry.path());
    }
  }
  std::sort(files.begin(), files.end());

  if (files.empty()) {
    result.error = join_error(directory, "no *.json locale files");
    return result;
  }

  // Атомарная замена: ошибка любого файла оставляет прежнюю таблицу.
  Locales next;
  for (const std::filesystem::path& file : files) {
    const LoadResult one = load_file_into(file.stem().string(), file, next);
    if (!one.error.empty()) {
      result.error = one.error;
      return result;
    }
    result.loaded = result.loaded || one.loaded;
  }

  locales_ = std::move(next);
  return result;
}

bool LocaleTable::has_locale(std::string_view code) const {
  return find_texts(code) != nullptr;
}

std::size_t LocaleTable::size(std::string_view code) const {
  const Texts* texts = find_texts(code);
  return texts == nullptr ? 0 : texts->size();
}

std::vector<std::string> LocaleTable::keys(std::string_view code) const {
  std::vector<std::string> result;
  const Texts* texts = find_texts(code);
  if (texts == nullptr) {
    return result;
  }
  result.reserve(texts->size());
  for (const auto& entry : *texts) {
    result.push_back(entry.first);
  }
  return result;
}

std::vector<std::string> LocaleTable::locales() const {
  std::vector<std::string> result;
  result.reserve(locales_.size());
  for (const auto& entry : locales_) {
    result.push_back(entry.first);
  }
  return result;
}

bool LocaleTable::set_locale(std::string_view code) {
  if (find_texts(code) == nullptr) {
    return false;
  }
  active_.assign(code);
  return true;
}

bool LocaleTable::has(std::string_view key) const noexcept {
  const Texts* texts = find_texts(active_);
  if (texts != nullptr && texts->find(key) != texts->end()) {
    return true;
  }
  if (std::string_view(active_) == kFallbackLocale) {
    return false;
  }
  const Texts* fallback = find_texts(kFallbackLocale);
  return fallback != nullptr && fallback->find(key) != fallback->end();
}

std::string_view LocaleTable::tr(std::string_view key) const noexcept {
  return resolve(key);
}

std::string LocaleTable::tr(std::string_view key, std::span<const LocaleArg> args) const {
  return format(resolve(key), args);
}

std::string LocaleTable::tr(std::string_view key, std::initializer_list<LocaleArg> args) const {
  return tr(key, std::span<const LocaleArg>(args.begin(), args.size()));
}

std::string LocaleTable::format(std::string_view text, std::span<const LocaleArg> args) {
  std::string result;
  result.reserve(text.size() + 16);

  std::size_t pos = 0;
  while (pos < text.size()) {
    const char current = text[pos];
    if (current != '{') {
      result.push_back(current);
      ++pos;
      continue;
    }

    const std::size_t close = text.find('}', pos + 1);
    if (close == std::string_view::npos) {
      // Незакрытый плейсхолдер — копируем остаток как есть.
      result.append(text.substr(pos));
      break;
    }

    const std::string_view name = text.substr(pos + 1, close - pos - 1);
    const LocaleArg* match = nullptr;
    for (const LocaleArg& arg : args) {
      if (arg.name == name) {
        match = &arg;
        break;
      }
    }

    if (match == nullptr || name.empty()) {
      // Нет аргумента (или пустое имя) — плейсхолдер остаётся в тексте.
      result.append(text.substr(pos, close - pos + 1));
    } else {
      result.append(match->value);
    }
    pos = close + 1;
  }

  return result;
}

LocaleTable::LoadResult LocaleTable::load_file_into(std::string_view code,
                                                    const std::filesystem::path& path,
                                                    Locales& out) const {
  LoadResult result;
  if (code.empty()) {
    result.error = join_error(path, "empty locale code");
    return result;
  }

  std::error_code ec;
  const bool is_file = std::filesystem::is_regular_file(path, ec);
  if (ec || !is_file) {
    result.error = join_error(path, "locale file not found");
    return result;
  }

  simdjson::dom::parser parser;
  simdjson::dom::element document;
  const simdjson::error_code parse_error = parser.load(path.string()).get(document);
  if (parse_error != simdjson::SUCCESS) {
    result.error = join_error(path, simdjson::error_message(parse_error));
    return result;
  }

  simdjson::dom::object object;
  const simdjson::error_code root_error = document.get_object().get(object);
  if (root_error != simdjson::SUCCESS) {
    result.error = join_error(path, "root must be a JSON object of string values");
    return result;
  }

  Texts texts;
  for (const auto& field : object) {
    std::string_view text;
    const simdjson::error_code value_error = field.value.get_string().get(text);
    if (value_error != simdjson::SUCCESS) {
      std::string message = "value of '";
      message.append(field.key);
      message += "' is not a string";
      result.error = join_error(path, message);
      return result;
    }
    texts.insert_or_assign(std::string(field.key), std::string(text));
  }

  out.insert_or_assign(std::string(code), std::move(texts));
  result.loaded = true;
  return result;
}

const LocaleTable::Texts* LocaleTable::find_texts(std::string_view code) const noexcept {
  const auto iterator = locales_.find(code);
  return iterator == locales_.end() ? nullptr : &iterator->second;
}

std::string_view LocaleTable::resolve(std::string_view key) const noexcept {
  const Texts* texts = find_texts(active_);
  if (texts != nullptr) {
    const auto iterator = texts->find(key);
    if (iterator != texts->end()) {
      return iterator->second;
    }
  }

  if (std::string_view(active_) != kFallbackLocale) {
    const Texts* fallback = find_texts(kFallbackLocale);
    if (fallback != nullptr) {
      const auto iterator = fallback->find(key);
      if (iterator != fallback->end()) {
        return iterator->second;
      }
    }
  }

  return key;
}

// --- Множественные формы (M2-LOC-02) -------------------------------------

PluralCategory plural_category(std::string_view locale, std::uint64_t count) noexcept {
  if (locale == "ru") {
    const std::uint64_t mod10 = count % 10;
    const std::uint64_t mod100 = count % 100;
    if (mod10 == 1 && mod100 != 11) {
      return PluralCategory::One;
    }
    if (mod10 >= 2 && mod10 <= 4 && (mod100 < 12 || mod100 > 14)) {
      return PluralCategory::Few;
    }
    return PluralCategory::Many;
  }
  // "en" и неизвестные локали: 1 -> one, иначе other.
  return count == 1 ? PluralCategory::One : PluralCategory::Other;
}

std::string_view plural_suffix(PluralCategory category) noexcept {
  switch (category) {
  case PluralCategory::One:
    return "one";
  case PluralCategory::Few:
    return "few";
  case PluralCategory::Many:
    return "many";
  case PluralCategory::Other:
    return "other";
  }
  return "other";
}

std::string_view trn_text(const LocaleTable& table, std::string_view key, std::uint64_t count) {
  const std::string_view suffix = plural_suffix(plural_category(table.locale(), count));

  // Собираем `key.suffix` во временную строку только для поиска. `has`/`tr`
  // используют гетерогенный поиск; возвращаемый view указывает в таблицу.
  std::string variant;
  variant.reserve(key.size() + 1 + suffix.size());
  variant.append(key);
  variant.push_back('.');
  variant.append(suffix);

  if (table.has(variant)) {
    return table.tr(variant);
  }
  // Формы нет (ни в активной, ни в fallback) — базовый ключ или сам ключ.
  return table.tr(key);
}

std::string trn(const LocaleTable& table, std::string_view key, std::uint64_t count,
                std::span<const LocaleArg> args) {
  const std::string_view text = trn_text(table, key, count);

  for (const LocaleArg& arg : args) {
    if (arg.name == "count") {
      // Вызывающий сам задал {count}: не подменяем его значение.
      return LocaleTable::format(text, args);
    }
  }

  const std::string count_text = std::to_string(count);
  std::vector<LocaleArg> all;
  all.reserve(args.size() + 1);
  all.push_back(LocaleArg{"count", count_text});
  for (const LocaleArg& arg : args) {
    all.push_back(arg);
  }
  return LocaleTable::format(text, all);
}

std::string trn(const LocaleTable& table, std::string_view key, std::uint64_t count,
                std::initializer_list<LocaleArg> args) {
  return trn(table, key, count, std::span<const LocaleArg>(args.begin(), args.size()));
}

} // namespace nd
