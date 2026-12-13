// tests/data/loc/test_locale_table.cpp — тесты задачи M2-LOC-01.
//
// Зона: tests/data/loc/** (AGENTS.md §2).
//
// Покрытие:
//   * загрузка ru/en из каталога (эталонный payload fixtures/shipped),
//     полнота набора (>= 20 ключей), совпадение наборов ключей;
//   * set_locale переключает активную таблицу, tr отдаёт текст локали;
//   * отсутствующий ключ -> сам ключ, has() это отражает;
//   * отсутствующий в ru ключ берётся из en (fallback), включая ключи,
//     которых нет в активной локали вообще;
//   * подстановка {name}: один аргумент, несколько, обратный порядок пар;
//   * отсутствующий аргумент оставляет плейсхолдер как есть;
//   * повторная загрузка одной локали сохраняет остальные и заменяет текст;
//   * битый JSON и отсутствующий файл дают ошибку и не портят таблицу;
//   * UTF-8 в ru-текстах корректен (валидатор многобайтных последовательностей);
//   * каталог locales/ репозитория загружается, если он существует;
//   * множественные формы (M2-LOC-02): категории ru/en (1/2/5/21), выбор формы
//     ru -> en fallback, базовый ключ и missing key -> key.
//
// Эталонный payload fixtures/shipped повторяет то, что должно лежать в
// locales/{ru,en}.json: каталог locales/** пишет владелец контента (см. отчёт
// M2-LOC-01), поэтому основной набор проверяется здесь, а repo-каталог — как
// дополнительная проверка при его наличии.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "locale_table.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#ifndef NEON_PROJECT_SOURCE_DIR
#error "NEON_PROJECT_SOURCE_DIR must be defined by tests/data/loc/CMakeLists.txt"
#endif

namespace {

std::filesystem::path project_root() {
  return std::filesystem::path(NEON_PROJECT_SOURCE_DIR);
}

std::filesystem::path fixture(std::string_view name) {
  return project_root() / "tests/data/loc/fixtures" / std::string(name);
}

std::filesystem::path shipped_dir() {
  return project_root() / "tests/data/loc/fixtures/shipped";
}

std::filesystem::path plural_dir() {
  return project_root() / "tests/data/loc/fixtures/plural";
}

std::filesystem::path repo_locales_dir() {
  return project_root() / "locales";
}

// Проверяет, что текст — корректный UTF-8 (без surrogate/overlong проверок:
// для наших данных достаточно структуры последовательностей).
bool is_valid_utf8(std::string_view text) {
  std::size_t index = 0;
  while (index < text.size()) {
    const auto lead = static_cast<unsigned char>(text[index]);
    if (lead < 0x80u) {
      ++index;
      continue;
    }

    std::size_t extra = 0;
    if ((lead & 0xE0u) == 0xC0u) {
      extra = 1;
    } else if ((lead & 0xF0u) == 0xE0u) {
      extra = 2;
    } else if ((lead & 0xF8u) == 0xF0u) {
      extra = 3;
    } else {
      return false;
    }

    if (index + extra >= text.size()) {
      return false;
    }
    for (std::size_t offset = 1; offset <= extra; ++offset) {
      if ((static_cast<unsigned char>(text[index + offset]) & 0xC0u) != 0x80u) {
        return false;
      }
    }
    index += extra + 1;
  }
  return true;
}

bool has_cyrillic(std::string_view text) {
  for (std::size_t index = 0; index + 1 < text.size(); ++index) {
    const auto lead = static_cast<unsigned char>(text[index]);
    const auto next = static_cast<unsigned char>(text[index + 1]);
    if ((lead == 0xD0u || lead == 0xD1u) && (next & 0xC0u) == 0x80u) {
      return true;
    }
  }
  return false;
}

} // namespace

TEST_CASE("data_loc: ru and en load from a locale directory", "[data_loc]") {
  nd::LocaleTable table;
  const nd::LocaleTable::LoadResult result = table.load_directory(shipped_dir());

  REQUIRE(result.error.empty());
  REQUIRE(result.loaded);
  REQUIRE(table.has_locale("ru"));
  REQUIRE(table.has_locale("en"));
  REQUIRE(table.size("ru") >= 20);
  REQUIRE(table.size("en") >= 20);

  // Наборы ключей должны совпадать: иначе fallback скрывает дыры в файлах.
  REQUIRE(table.keys("ru") == table.keys("en"));

  const std::vector<std::string> locales = table.locales();
  REQUIRE(locales.size() == 2);
  REQUIRE(locales[0] == "en");
  REQUIRE(locales[1] == "ru");
}

TEST_CASE("data_loc: set_locale switches the active table", "[data_loc]") {
  nd::LocaleTable table;
  REQUIRE(table.load_directory(shipped_dir()).error.empty());

  REQUIRE(table.locale() == "en");
  REQUIRE(table.set_locale("en"));
  REQUIRE(table.tr("ui.save") == "Save");
  REQUIRE(table.tr("ui.load") == "Load");

  REQUIRE(table.set_locale("ru"));
  REQUIRE(table.locale() == "ru");
  REQUIRE(table.tr("ui.save") == "Сохранить");
  REQUIRE(table.tr("ui.load") == "Загрузить");
  REQUIRE(table.tr("item.rifle_ak") == "Автомат АК");
  REQUIRE(table.tr("machine.smelter") == "Плавильня");
}

TEST_CASE("data_loc: a missing key resolves to the key itself", "[data_loc]") {
  nd::LocaleTable empty;
  REQUIRE(empty.tr("ui.missing") == "ui.missing");
  REQUIRE_FALSE(empty.has("ui.missing"));

  nd::LocaleTable table;
  REQUIRE(table.load_directory(shipped_dir()).error.empty());
  REQUIRE(table.set_locale("en"));
  REQUIRE(table.tr("ui.does_not_exist") == "ui.does_not_exist");
  REQUIRE_FALSE(table.has("ui.does_not_exist"));
  REQUIRE(table.has("ui.save"));
}

TEST_CASE("data_loc: a missing ru key falls back to en", "[data_loc]") {
  nd::LocaleTable table;
  REQUIRE(table.load_file("ru", fixture("ru.json")).error.empty());
  REQUIRE(table.load_file("en", fixture("en.json")).error.empty());
  REQUIRE(table.set_locale("ru"));

  REQUIRE(table.tr("ui.save") == "Тест-сохранить"); // есть в ru
  REQUIRE(table.tr("ui.load") == "Test load");      // fallback en
  REQUIRE(table.tr("only_en") == "English only");   // только в en
  REQUIRE(table.has("ui.load"));
  REQUIRE(table.has("only_en"));
  REQUIRE(table.tr("nothing.here") == "nothing.here");
}

TEST_CASE("data_loc: placeholders are substituted", "[data_loc]") {
  nd::LocaleTable single;
  REQUIRE(single.load_file("en", fixture("en.json")).error.empty());
  REQUIRE(single.set_locale("en"));

  const std::string greeting = single.tr("greet", {{"name", "Vera"}});
  REQUIRE(greeting == "Hello, Vera!");

  nd::LocaleTable multiple;
  REQUIRE(multiple.load_directory(shipped_dir()).error.empty());
  REQUIRE(multiple.set_locale("en"));

  // Порядок пар не важен: подстановка идёт по имени плейсхолдера.
  const std::string saved = multiple.tr("ui.game_saved", {{"date", "2026-12-13"}, {"slot", "3"}});
  REQUIRE(saved == "Saved to slot 3 (2026-12-13)");

  const std::string one_of_two = multiple.tr("ui.game_saved", {{"slot", "5"}});
  REQUIRE(one_of_two == "Saved to slot 5 ({date})");

  REQUIRE(multiple.set_locale("ru"));
  const std::string saved_ru =
      multiple.tr("ui.game_saved", {{"slot", "3"}, {"date", "2026-12-13"}});
  REQUIRE(saved_ru == "Сохранено в слот 3 (2026-12-13)");
}

TEST_CASE("data_loc: an absent argument keeps the placeholder", "[data_loc]") {
  nd::LocaleTable table;
  REQUIRE(table.load_file("en", fixture("en.json")).error.empty());
  REQUIRE(table.set_locale("en"));

  const std::string unrelated = table.tr("greet", {{"other", "x"}});
  REQUIRE(unrelated == "Hello, {name}!");

  const std::string no_args = table.tr("greet", std::span<const nd::LocaleArg>{});
  REQUIRE(no_args == "Hello, {name}!");

  // Незакрытый плейсхолдер не съедает остаток строки.
  REQUIRE(nd::LocaleTable::format("tail {", std::span<const nd::LocaleArg>{}) == "tail {");
  REQUIRE(nd::LocaleTable::format("{}", std::span<const nd::LocaleArg>{}) == "{}");
}

TEST_CASE("data_loc: reloading one locale keeps the others", "[data_loc]") {
  nd::LocaleTable table;
  REQUIRE(table.load_file("ru", fixture("ru.json")).error.empty());
  REQUIRE(table.load_file("en", fixture("en.json")).error.empty());
  REQUIRE(table.set_locale("ru"));
  REQUIRE(table.tr("ui.save") == "Тест-сохранить");

  REQUIRE(table.load_file("ru", fixture("ru_reload.json")).error.empty());
  REQUIRE(table.size("ru") == 1);
  REQUIRE(table.tr("ui.save") == "Тест-перезагрузить");
  REQUIRE(table.tr("ui.load") == "Test load"); // en не тронут

  // Смена активной локали после перезагрузки работает по-прежнему.
  REQUIRE(table.set_locale("en"));
  REQUIRE(table.tr("ui.save") == "Test save");
}

TEST_CASE("data_loc: invalid JSON reports an error and keeps the table", "[data_loc]") {
  nd::LocaleTable table;
  REQUIRE(table.load_file("en", fixture("en.json")).error.empty());

  const nd::LocaleTable::LoadResult bad = table.load_file("ru", fixture("bad.json"));
  REQUIRE_FALSE(bad.loaded);
  REQUIRE(bad.error.empty() == false);
  REQUIRE_FALSE(table.has_locale("ru"));

  REQUIRE(table.set_locale("en"));
  REQUIRE(table.tr("ui.load") == "Test load");
}

TEST_CASE("data_loc: a missing file reports an error", "[data_loc]") {
  nd::LocaleTable table;
  const nd::LocaleTable::LoadResult missing = table.load_file("ru", fixture("nope.json"));
  REQUIRE_FALSE(missing.loaded);
  REQUIRE(missing.error.empty() == false);
  REQUIRE_FALSE(table.has_locale("ru"));
}

TEST_CASE("data_loc: an unknown locale is rejected", "[data_loc]") {
  nd::LocaleTable table;
  REQUIRE(table.load_directory(shipped_dir()).error.empty());

  REQUIRE_FALSE(table.set_locale("de"));
  REQUIRE(table.locale() == "en");
  REQUIRE(table.tr("ui.save") == "Save");
}

TEST_CASE("data_loc: ru texts are valid UTF-8", "[data_loc]") {
  nd::LocaleTable table;
  REQUIRE(table.load_directory(shipped_dir()).error.empty());
  REQUIRE(table.set_locale("ru"));

  const std::string_view save = table.tr("ui.save");
  REQUIRE(save == "Сохранить");
  REQUIRE(is_valid_utf8(save));
  REQUIRE(has_cyrillic(save));

  // «×» в ключе патрона — двухбайтовый UTF-8, проверяет перенос без порчи.
  const std::string_view ammo = table.tr("item.ammo_762x39");
  REQUIRE(ammo == "Патрон 7,62×39");
  REQUIRE(is_valid_utf8(ammo));

  const std::string_view saved = table.tr("ui.game_saved");
  REQUIRE(is_valid_utf8(saved));
  REQUIRE(has_cyrillic(saved));

  // Тексты языков различаются, а не подменяются fallback'ом.
  REQUIRE(table.set_locale("en"));
  REQUIRE(table.tr("ui.save") != save);
}

TEST_CASE("data_loc: repo locales directory is loadable when present", "[data_loc]") {
  std::error_code ec;
  const bool present = std::filesystem::is_directory(repo_locales_dir(), ec);
  if (ec || !present) {
    // locales/** пишет владелец контента; до его появления эталонный payload
    // проверяется в fixtures/shipped.
    return;
  }

  nd::LocaleTable table;
  const nd::LocaleTable::LoadResult result = table.load_directory(repo_locales_dir());
  REQUIRE(result.error.empty());
  REQUIRE(table.has_locale("ru"));
  REQUIRE(table.has_locale("en"));
  REQUIRE(table.size("ru") >= 20);
  REQUIRE(table.keys("ru") == table.keys("en"));

  REQUIRE(table.set_locale("ru"));
  const std::string_view save = table.tr("ui.save");
  REQUIRE_FALSE(save.empty());
  REQUIRE(is_valid_utf8(save));

  // Тексты должны совпадать с эталонным payload: так расхождение locales/ и
  // fixtures/shipped ловится сразу, а не всплывает у игрока.
  nd::LocaleTable canonical;
  REQUIRE(canonical.load_directory(shipped_dir()).error.empty());
  const auto check_locale_matches = [&canonical, &table](std::string_view code) {
    REQUIRE(canonical.set_locale(code));
    REQUIRE(table.set_locale(code));
    for (const std::string& key : canonical.keys(code)) {
      REQUIRE(table.tr(key) == canonical.tr(key));
    }
  };
  check_locale_matches("ru");
  check_locale_matches("en");
}

TEST_CASE("data_loc: plural categories follow ru and en rules", "[data_loc]") {
  // Русский: one для 1/21/101, few для 2..4/22, many для 5..20/11..14.
  REQUIRE(nd::plural_category("ru", 0) == nd::PluralCategory::Many);
  REQUIRE(nd::plural_category("ru", 1) == nd::PluralCategory::One);
  REQUIRE(nd::plural_category("ru", 2) == nd::PluralCategory::Few);
  REQUIRE(nd::plural_category("ru", 4) == nd::PluralCategory::Few);
  REQUIRE(nd::plural_category("ru", 5) == nd::PluralCategory::Many);
  REQUIRE(nd::plural_category("ru", 11) == nd::PluralCategory::Many);
  REQUIRE(nd::plural_category("ru", 12) == nd::PluralCategory::Many);
  REQUIRE(nd::plural_category("ru", 21) == nd::PluralCategory::One);
  REQUIRE(nd::plural_category("ru", 22) == nd::PluralCategory::Few);
  REQUIRE(nd::plural_category("ru", 25) == nd::PluralCategory::Many);
  REQUIRE(nd::plural_category("ru", 101) == nd::PluralCategory::One);
  REQUIRE(nd::plural_category("ru", 111) == nd::PluralCategory::Many);

  // Английский: one только для 1, остальное other.
  REQUIRE(nd::plural_category("en", 1) == nd::PluralCategory::One);
  REQUIRE(nd::plural_category("en", 0) == nd::PluralCategory::Other);
  REQUIRE(nd::plural_category("en", 2) == nd::PluralCategory::Other);
  REQUIRE(nd::plural_category("en", 21) == nd::PluralCategory::Other);

  REQUIRE(nd::plural_suffix(nd::PluralCategory::One) == "one");
  REQUIRE(nd::plural_suffix(nd::PluralCategory::Few) == "few");
  REQUIRE(nd::plural_suffix(nd::PluralCategory::Many) == "many");
  REQUIRE(nd::plural_suffix(nd::PluralCategory::Other) == "other");
}

TEST_CASE("data_loc: ru plural forms 1/2/5/21 are selected and formatted", "[data_loc]") {
  nd::LocaleTable table;
  REQUIRE(table.load_directory(plural_dir()).error.empty());
  REQUIRE(table.set_locale("ru"));

  REQUIRE(nd::trn(table, "item.count", 1) == "1 предмет");
  REQUIRE(nd::trn(table, "item.count", 2) == "2 предмета");
  REQUIRE(nd::trn(table, "item.count", 5) == "5 предметов");
  REQUIRE(nd::trn(table, "item.count", 21) == "21 предмет");
  REQUIRE(nd::trn(table, "item.count", 22) == "22 предмета");
  REQUIRE(nd::trn(table, "item.count", 11) == "11 предметов");

  // Дополнительные args подставляются вместе с авто-{count}.
  REQUIRE(nd::trn(table, "item.gift", 2, {{"name", "Vera"}}) == "2 подарка для Vera");

  // Неформатирующий вариант отдаёт сырой текст выбранной формы.
  const std::string_view raw = nd::trn_text(table, "item.count", 2);
  REQUIRE(raw == "{count} предмета");
}

TEST_CASE("data_loc: en plural forms use one/other", "[data_loc]") {
  nd::LocaleTable table;
  REQUIRE(table.load_directory(plural_dir()).error.empty());
  REQUIRE(table.set_locale("en"));

  REQUIRE(nd::trn(table, "item.count", 1) == "1 item");
  REQUIRE(nd::trn(table, "item.count", 2) == "2 items");
  REQUIRE(nd::trn(table, "item.count", 5) == "5 items");
  REQUIRE(nd::trn(table, "item.count", 21) == "21 items");
}

TEST_CASE("data_loc: a missing plural form falls back ru -> en", "[data_loc]") {
  nd::LocaleTable table;
  REQUIRE(table.load_directory(plural_dir()).error.empty());
  REQUIRE(table.set_locale("ru"));

  // Формы *_fallback есть только в en, но активная локаль ru.
  REQUIRE(nd::trn(table, "unit.fallback", 1) == "1 fallback item");
  REQUIRE(nd::trn(table, "unit.fallback", 2) == "2 fallback items");
  REQUIRE(nd::trn(table, "unit.fallback", 5) == "5 fallback items");
}

TEST_CASE("data_loc: plural base key and missing key fallbacks", "[data_loc]") {
  nd::LocaleTable table;
  REQUIRE(table.load_directory(plural_dir()).error.empty());

  // Вариантов формы нет — берётся базовый ключ и форматируется.
  REQUIRE(table.set_locale("ru"));
  REQUIRE(nd::trn(table, "unit.base", 3) == "штук: 3");
  REQUIRE(table.set_locale("en"));
  REQUIRE(nd::trn(table, "unit.base", 3) == "3 pcs");

  // Ключа нет нигде — возвращается сам ключ (missing key -> key).
  REQUIRE(nd::trn(table, "no.such.key", 3) == "no.such.key");
  REQUIRE(nd::trn_text(table, "no.such.key", 3) == "no.such.key");
  REQUIRE_FALSE(table.has("no.such.key"));
}
