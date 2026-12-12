// tests/data/registry — тесты RegistryStore и Registry view (M2-REG-01).
//
// Зона: tests/data/registry/** (AGENTS.md §2). Файл подключается автоматически
// через tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt).
//
// Покрытие:
//   * 3 материала + 2 предмета: сортировка по key, stable DefId 1..N,
//     typed accessors, def()/find() и id->index через повторный finalize;
//   * def(DefKind, id) с неверным/чужим видом -> nullopt, отсутствующий id ->
//     nullptr/kInvalidDef;
//   * повторный finalize не меняет DefId;
//   * borrowed view живёт, пока жив store (в том числе после move store).
//
// Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
// иначе встроенный mini-раннер.
//
// Собирать: cmake --build build/tasks/M2-REG-01 --target data_registry_tests
// Тест:     ctest --test-dir build/tasks/M2-REG-01 -R data_registry

#include <string>
#include <utility>
#include <variant>

#include "registry_store.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::MaterialDef make_material(std::string key, float density_kg_m3) {
  nd::MaterialDef def;
  def.key = std::move(key);
  def.name_key = def.key + ".name";
  def.density_kg_m3 = density_kg_m3;
  return def;
}

nd::ItemDef make_item(std::string key, nd::ItemCategory category) {
  nd::ItemDef def;
  def.key = std::move(key);
  def.name_key = def.key + ".name";
  def.category = category;
  return def;
}

} // namespace

TEST_CASE("data_registry: sorted stable ids, typed accessors and lookups", "[data_registry]") {
  nd::RegistryStore store;
  // Добавляем вразнобой: после finalize порядок задаётся ключом.
  store.add_material(make_material("material:zinc", 7140.0f));
  store.add_material(make_material("material:iron", 7874.0f));
  store.add_material(make_material("material:copper", 8960.0f));
  store.add_item(make_item("item:widget", nd::ItemCategory::Component));
  store.add_item(make_item("item:gadget", nd::ItemCategory::Tool));

  store.finalize();

  CHECK(store.finalized());
  CHECK(store.size(nd::DefKind::Material) == 3);
  CHECK(store.size(nd::DefKind::Item) == 2);
  CHECK(store.size(nd::DefKind::Machine) == 0);
  CHECK(store.size(nd::DefKind::Material) + store.size(nd::DefKind::Item) == 5);

  const nd::Registry view = store.view();

  // Сортировка по полному ключу, DefId = index + 1 в своём пространстве.
  const nd::MaterialDef* copper = view.material(1);
  REQUIRE(copper != nullptr);
  CHECK(copper->key == "material:copper");
  CHECK(copper->id == 1);
  CHECK(copper->density_kg_m3 == 8960.0f);

  const nd::MaterialDef* iron = view.material(2);
  REQUIRE(iron != nullptr);
  CHECK(iron->key == "material:iron");
  CHECK(iron->id == 2);

  const nd::MaterialDef* zinc = view.material(3);
  REQUIRE(zinc != nullptr);
  CHECK(zinc->key == "material:zinc");
  CHECK(zinc->id == 3);

  const nd::ItemDef* gadget = view.item(1);
  REQUIRE(gadget != nullptr);
  CHECK(gadget->key == "item:gadget");
  CHECK(gadget->id == 1);
  CHECK(gadget->category == nd::ItemCategory::Tool);

  const nd::ItemDef* widget = view.item(2);
  REQUIRE(widget != nullptr);
  CHECK(widget->key == "item:widget");
  CHECK(widget->id == 2);

  // Boundary lookup.
  CHECK(view.find("material:iron") == 2);
  CHECK(view.find("item:widget") == 2);
  CHECK(view.find(nd::DefKind::Material, "iron") == 2);
  CHECK(view.find(nd::DefKind::Material, "material:iron") == 2);
  CHECK(view.find(nd::DefKind::Item, "gadget") == 1);
  CHECK(view.find("material:unknown") == nd::kInvalidDef);
  CHECK(view.find("unknown:iron") == nd::kInvalidDef);
  CHECK(view.find(nd::DefKind::Item, "material:iron") == nd::kInvalidDef);
  CHECK(view.find(nd::DefKind::Item, "iron") == nd::kInvalidDef);
  CHECK(view.find(nd::DefKind::Count, "iron") == nd::kInvalidDef);

  // Generic def() возвращает активную альтернативу нужного типа.
  const auto iron_ref = view.def(nd::DefKind::Material, 2);
  REQUIRE(iron_ref.has_value());
  const auto* iron_variant = std::get_if<const nd::MaterialDef*>(&*iron_ref);
  REQUIRE(iron_variant != nullptr);
  CHECK((*iron_variant)->key == "material:iron");

  const auto widget_ref = view.def(nd::DefKind::Item, 2);
  REQUIRE(widget_ref.has_value());
  const auto* widget_variant = std::get_if<const nd::ItemDef*>(&*widget_ref);
  REQUIRE(widget_variant != nullptr);
  CHECK((*widget_variant)->key == "item:widget");

  // Отсутствующий id и неверный/невалидный DefKind.
  CHECK(view.material(0) == nullptr);
  CHECK(view.material(4) == nullptr);
  CHECK(view.item(0) == nullptr);
  CHECK(view.item(3) == nullptr);
  CHECK(view.creature(1) == nullptr);
  CHECK_FALSE(view.def(nd::DefKind::Material, 0).has_value());
  CHECK_FALSE(view.def(nd::DefKind::Material, 4).has_value());
  CHECK_FALSE(view.def(nd::DefKind::Item, 3).has_value());
  CHECK_FALSE(view.def(nd::DefKind::Count, 1).has_value());
  CHECK_FALSE(view.def(static_cast<nd::DefKind>(200), 1).has_value());

  // Пустой/дефолтный view ведёт себя как «нет дефов».
  const nd::Registry empty;
  CHECK(empty.material(1) == nullptr);
  CHECK(empty.find("material:iron") == nd::kInvalidDef);
  CHECK(empty.find(nd::DefKind::Material, "iron") == nd::kInvalidDef);
  CHECK_FALSE(empty.def(nd::DefKind::Material, 1).has_value());
}

TEST_CASE("data_registry: repeated finalize keeps DefId stable", "[data_registry]") {
  nd::RegistryStore store;
  store.add_material(make_material("material:zinc", 7140.0f));
  store.add_material(make_material("material:iron", 7874.0f));
  store.add_material(make_material("material:copper", 8960.0f));
  store.add_item(make_item("item:widget", nd::ItemCategory::Component));
  store.add_item(make_item("item:gadget", nd::ItemCategory::Tool));

  store.finalize();
  const nd::Registry first = store.view();
  const nd::DefId iron_id = first.find("material:iron");
  const nd::DefId gadget_id = first.find("item:gadget");
  REQUIRE(iron_id == 2);
  REQUIRE(gadget_id == 1);

  store.finalize();
  const nd::Registry second = store.view();

  CHECK(store.finalized());
  CHECK(second.find("material:iron") == iron_id);
  CHECK(second.find("item:gadget") == gadget_id);
  CHECK(second.material(iron_id) != nullptr);
  CHECK(second.material(iron_id)->id == iron_id);
  CHECK(second.material(iron_id)->key == "material:iron");
  CHECK(second.item(gadget_id) != nullptr);
  CHECK(second.item(gadget_id)->id == gadget_id);

  // Каждый id сохраняет свой ключ между finalize.
  for (nd::DefId id = 1; id <= 3; ++id) {
    const nd::MaterialDef* before = first.material(id);
    const nd::MaterialDef* after = second.material(id);
    REQUIRE(before != nullptr);
    REQUIRE(after != nullptr);
    CHECK(after->key == before->key);
    CHECK(after->id == id);
  }
}

TEST_CASE("data_registry: view borrows store state for the store lifetime", "[data_registry]") {
  nd::RegistryStore store;
  store.add_material(make_material("material:iron", 7874.0f));
  store.finalize();

  const nd::Registry view = store.view();
  const nd::MaterialDef* iron = view.material(1);
  REQUIRE(iron != nullptr);
  CHECK(iron->key == "material:iron");

  // Копия view смотрит в тот же Impl, а не копирует дефы.
  const nd::Registry view_copy = view;
  CHECK(view_copy.material(1) == iron);

  // Move store переносит только владение Impl: адрес дефов не меняется.
  nd::RegistryStore moved = std::move(store);
  CHECK(view.material(1) == iron);
  CHECK(moved.view().material(1) == iron);
  CHECK(moved.view().find("material:iron") == 1);

  moved.finalize();
  const nd::MaterialDef* iron_after = moved.view().material(1);
  REQUIRE(iron_after != nullptr);
  CHECK(iron_after->key == "material:iron");
  CHECK(iron_after->id == 1);
}
