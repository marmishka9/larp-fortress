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
//   * borrowed view живёт, пока жив store (в том числе после move store);
//   * версии: atomic replace/clear_history, старые view и указатели на дефы
//     живы после замены, нефинализированная замена отвергается;
//   * поиск по key стабилен в пределах версии и на старом view после замены.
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

TEST_CASE("data_registry: versions and atomic replacement keep old views alive",
          "[data_registry]") {
  nd::RegistryStore base;
  base.add_material(make_material("material:iron", 7874.0f));
  base.add_material(make_material("material:zinc", 7140.0f));
  CHECK(base.version() == nd::kNoRegistryVersion);
  CHECK_FALSE(base.finalized());
  CHECK(base.history_size() == 0);

  base.finalize();
  const nd::RegistryVersion first = base.version();
  REQUIRE(first != nd::kNoRegistryVersion);
  CHECK(base.finalized());
  CHECK(base.history_size() == 1);
  CHECK(base.has_version(first));
  CHECK_FALSE(base.has_version(nd::kNoRegistryVersion));

  const nd::Registry old_view = base.view();
  const nd::DefId iron_id = old_view.find("material:iron");
  REQUIRE(iron_id != nd::kInvalidDef);
  const nd::MaterialDef* old_iron = old_view.material(iron_id);
  REQUIRE(old_iron != nullptr);
  CHECK(old_iron->key == "material:iron");

  // Замена собирается в отдельном store (как в загрузчике) и публикуется
  // атомарно: iron + zinc + copper.
  nd::RegistryStore staging;
  staging.add_material(make_material("material:copper", 8960.0f));
  staging.add_material(make_material("material:iron", 7874.0f));
  staging.add_material(make_material("material:zinc", 7140.0f));
  staging.finalize();

  const nd::RegistryVersion second = base.replace(std::move(staging));
  REQUIRE(second != nd::kNoRegistryVersion);
  CHECK(second != first);
  CHECK(base.version() == second);
  CHECK(base.history_size() == 2);
  CHECK(base.has_version(first));
  CHECK(base.has_version(second));

  // Старый view и его указатели живы и не видят новые дефы.
  CHECK(old_view.material(iron_id) == old_iron);
  CHECK(old_view.find("material:iron") == iron_id);
  CHECK(old_view.find("material:copper") == nd::kInvalidDef);

  // Активная и версионные view разрешают полный key в деф с тем же key.
  const nd::Registry v1 = base.view(first);
  const nd::Registry v2 = base.view(second);
  CHECK(base.view().find("material:copper") != nd::kInvalidDef);
  for (const char* key : {"material:iron", "material:zinc"}) {
    const nd::DefId id1 = v1.find(key);
    const nd::DefId id2 = v2.find(key);
    REQUIRE(id1 != nd::kInvalidDef);
    REQUIRE(id2 != nd::kInvalidDef);
    REQUIRE(v1.material(id1) != nullptr);
    REQUIRE(v2.material(id2) != nullptr);
    CHECK(v1.material(id1)->key == key);
    CHECK(v2.material(id2)->key == key);
    CHECK(v1.find(nd::DefKind::Material, v1.material(id1)->key) == id1);
    CHECK(v2.find(nd::DefKind::Material, v2.material(id2)->key) == id2);
  }
  CHECK(v1.find("material:copper") == nd::kInvalidDef);
  CHECK(v2.find("material:copper") != nd::kInvalidDef);
  CHECK(base.view(9999).find("material:iron") == nd::kInvalidDef);
  CHECK(base.view(nd::kNoRegistryVersion).find("material:iron") == nd::kInvalidDef);
}

TEST_CASE("data_registry: replace rejects an unfinished set atomically", "[data_registry]") {
  nd::RegistryStore store;
  store.add_material(make_material("material:iron", 7874.0f));
  store.finalize();
  const nd::RegistryVersion version = store.version();
  const std::size_t history = store.history_size();
  const nd::Registry old_view = store.view();
  const nd::DefId iron_id = old_view.find("material:iron");
  REQUIRE(iron_id != nd::kInvalidDef);
  const nd::MaterialDef* old_iron = old_view.material(iron_id);
  REQUIRE(old_iron != nullptr);

  // Нефинализированный набор не должен заменить текущий.
  nd::RegistryStore draft;
  draft.add_material(make_material("material:gold", 19300.0f));
  CHECK_FALSE(draft.finalized());

  CHECK(store.replace(std::move(draft)) == nd::kNoRegistryVersion);
  CHECK(store.version() == version);
  CHECK(store.history_size() == history);
  CHECK(store.finalized());
  CHECK(store.view().find("material:gold") == nd::kInvalidDef);
  CHECK(old_view.material(iron_id) == old_iron);
}

TEST_CASE("data_registry: key lookup stays stable across versions", "[data_registry]") {
  nd::RegistryStore store;
  store.add_material(make_material("material:iron", 7874.0f));
  store.add_material(make_material("material:zinc", 7140.0f));
  store.finalize();
  const nd::RegistryVersion first = store.version();

  const nd::Registry v1 = store.view();
  const nd::DefId iron_id = v1.find("material:iron");
  const nd::DefId zinc_id = v1.find("material:zinc");
  REQUIRE(iron_id != nd::kInvalidDef);
  REQUIRE(zinc_id != nd::kInvalidDef);
  CHECK(iron_id == 1);
  CHECK(zinc_id == 2);

  const nd::Registry old_view = store.view();

  // Новый key сортируется после существующих, поэтому их DefId не сдвигаются.
  nd::RegistryStore staging;
  staging.add_material(make_material("material:iron", 7874.0f));
  staging.add_material(make_material("material:zinc", 7140.0f));
  staging.add_material(make_material("material:zirconium", 6511.0f));
  staging.finalize();

  const nd::RegistryVersion second = store.replace(std::move(staging));
  REQUIRE(second != first);
  const nd::Registry v2 = store.view();

  CHECK(v2.find("material:iron") == iron_id);
  CHECK(v2.find("material:zinc") == zinc_id);
  CHECK(v2.find("material:zirconium") != nd::kInvalidDef);

  // Полный key всегда разрешается в деф с тем же key в своей версии.
  for (const char* key : {"material:iron", "material:zinc", "material:zirconium"}) {
    const nd::DefId id = v2.find(key);
    REQUIRE(id != nd::kInvalidDef);
    REQUIRE(v2.material(id) != nullptr);
    CHECK(v2.material(id)->key == key);
  }

  // Старый view не изменился и не знает новый key.
  CHECK(old_view.find("material:iron") == iron_id);
  CHECK(old_view.find("material:zinc") == zinc_id);
  CHECK(old_view.find("material:zirconium") == nd::kInvalidDef);
}

TEST_CASE("data_registry: repeated finalize keeps version and history", "[data_registry]") {
  nd::RegistryStore store;
  store.add_material(make_material("material:iron", 7874.0f));
  store.finalize();
  const nd::RegistryVersion version = store.version();
  const std::size_t history = store.history_size();

  store.finalize();
  CHECK(store.finalized());
  CHECK(store.version() == version);
  CHECK(store.history_size() == history);
  CHECK(store.view().find("material:iron") == 1);
}

TEST_CASE("data_registry: move assignment adopts new set and keeps old views", "[data_registry]") {
  nd::RegistryStore store;
  store.add_material(make_material("material:iron", 7874.0f));
  store.finalize();
  const nd::RegistryVersion first = store.version();
  const nd::Registry old_view = store.view();
  const nd::DefId iron_id = old_view.find("material:iron");
  REQUIRE(iron_id != nd::kInvalidDef);
  const nd::MaterialDef* old_iron = old_view.material(iron_id);
  REQUIRE(old_iron != nullptr);

  nd::RegistryStore staging;
  staging.add_material(make_material("material:iron", 7874.0f));
  staging.add_material(make_material("material:zinc", 7140.0f));
  staging.finalize();
  store = std::move(staging);

  CHECK(store.version() != first);
  CHECK(store.has_version(first));
  CHECK(store.has_version(store.version()));
  CHECK(store.history_size() == 2);
  CHECK(store.view().find("material:zinc") != nd::kInvalidDef);

  // Старый view по-прежнему отдаёт старый набор.
  CHECK(old_view.material(iron_id) == old_iron);
  CHECK(old_view.find("material:zinc") == nd::kInvalidDef);
}

TEST_CASE("data_registry: clear_history keeps only the active version", "[data_registry]") {
  nd::RegistryStore store;
  store.add_material(make_material("material:iron", 7874.0f));
  store.finalize();
  const nd::RegistryVersion first = store.version();

  nd::RegistryStore staging;
  staging.add_material(make_material("material:iron", 7874.0f));
  staging.add_material(make_material("material:zinc", 7140.0f));
  staging.finalize();
  const nd::RegistryVersion second = store.replace(std::move(staging));
  REQUIRE(store.history_size() == 2);

  store.clear_history();
  CHECK(store.history_size() == 1);
  CHECK_FALSE(store.has_version(first));
  CHECK(store.has_version(second));
  CHECK(store.version() == second);
  CHECK(store.view().find("material:iron") != nd::kInvalidDef);
  CHECK(store.view().find("material:zinc") != nd::kInvalidDef);
}
