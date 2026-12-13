// tests/combat/damage/test_damage.cpp — тесты задачи M7-DAMAGE-01.
//
// Зона: tests/combat/damage/** (AGENTS.md §2).
//
// Что проверяем (docs/SPEC.md §12.2–12.4):
//   * без брони попадание даёт рану: bleeding/pain/infection > 0, depth по
//     penetration, tissue_layer по толщинам части, Health теряет кровь;
//   * тонкая броня снижает энергию и penetration, рана остаётся;
//   * толстая броня останавливает удар: только тупая травма, без пробития;
//   * остановленный слабый удар раны не оставляет;
//   * слои складываются снаружи внутрь, каждый поглощает свою долю;
//   * покрытие по локациям: без шлема голова не защищена, торс защищён;
//   * частичное покрытие детерминировано сидом и даёт 0 < protected < всех;
//   * броня деградирует от поглощённой энергии и в итоге перестаёт держать;
//   * неизвестная часть и нулевая энергия — no-op без изменения состояния;
//   * глубокое попадание в кисть отделяет часть (severed) и убивает нервы;
//   * переполнение ран вливается в слабейшую, вектор не растёт;
//   * горячий путь не аллоцирует при готовом capacity и ничего не течёт.

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>

#include "armor.hpp"
#include "body_factory.hpp"
#include "contracts/combat.hpp"
#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"
#include "damage_system.hpp"
#include "registry_store.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

// --- счёт аллокаций (нужен только тесту про утечки/горячий путь) ------------
bool g_count_allocations = false;
std::size_t g_allocation_count = 0;
std::size_t g_live_allocations = 0;

std::size_t allocation_count() {
  return g_allocation_count;
}

std::size_t live_allocations() {
  return g_live_allocations;
}

constexpr std::uint32_t bit(nd::BodyFunction function) noexcept {
  return static_cast<std::uint32_t>(function);
}

// Толщины humanoid fast path как доли relative_size (как в data/bodies).
constexpr std::array<float, 6> kTissueRatios{0.0044f, 0.011f, 0.067f, 0.0044f, 0.0044f, 0.044f};

nd::BodyPartDef part(nd::BodyPartId id, nd::BodyPartId parent, float relative_size,
                     std::uint32_t functions, bool vital) {
  nd::BodyPartDef def;
  def.id = id;
  def.parent = parent;
  def.relative_size = relative_size;
  def.functions = functions;
  def.vital = vital;
  def.has_fast_tissues = true;
  for (std::size_t i = 0; i < kTissueRatios.size(); ++i) {
    def.fast_tissue_thickness_m[i] = relative_size * kTissueRatios[i];
  }
  return def;
}

// Компактное тело: торс, голова, рука, кисть, нога. Кисть — ребёнок руки,
// чтобы severed-рана на ней отрабатывала parent != 0.
nd::BodyPlanDef plan() {
  using nd::BodyFunction;
  nd::BodyPlanDef result;
  result.id = 7;
  result.key = "body:damage_test";
  result.parts.push_back(
      part(1, 0, 0.45f, bit(BodyFunction::Circulation) | bit(BodyFunction::Digestion), true));
  result.parts.push_back(part(2, 1, 0.08f,
                              bit(BodyFunction::Sight) | bit(BodyFunction::Hearing) |
                                  bit(BodyFunction::Breathing) | bit(BodyFunction::Speech),
                              true));
  result.parts.push_back(part(3, 1, 0.07f, bit(BodyFunction::Movement), false));
  result.parts.push_back(part(4, 3, 0.03f, bit(BodyFunction::Grip), false));
  result.parts.push_back(
      part(5, 1, 0.12f, bit(BodyFunction::Standing) | bit(BodyFunction::Movement), false));
  return result;
}

const nd::BodyPlanDef& test_plan() {
  static const nd::BodyPlanDef instance = plan();
  return instance;
}

// Тело + здоровье: для DamageSystem этого достаточно, HealthSystem не нужен.
struct Target {
  nd::Body body;
  nd::Health health;
};

Target make_target() {
  Target target;
  target.body = nd::body::build_body(test_plan());
  target.health.wounds.reserve(64);
  return target;
}

// --- материалы: сталь (hardness 800) и ткань (hardness 20) ----------------
nd::RegistryStore make_material_store() {
  nd::RegistryStore store;

  nd::MaterialDef steel;
  steel.key = "material:steel_plate";
  steel.name_key = "material:steel_plate.name";
  steel.hardness = 800.0f;
  steel.density_kg_m3 = 7850.0f;
  store.add_material(steel);

  nd::MaterialDef cloth;
  cloth.key = "material:cloth";
  cloth.name_key = "material:cloth.name";
  cloth.hardness = 20.0f;
  cloth.density_kg_m3 = 300.0f;
  store.add_material(cloth);

  store.finalize();
  return store;
}

const nd::Registry& material_registry() {
  static nd::RegistryStore store = make_material_store();
  static const nd::Registry view = store.view();
  return view;
}

nd::DefId material_id(const char* name) {
  return material_registry().find(nd::DefKind::Material, name);
}

nd::combat::ArmorLayer layer_of(nd::DefId material, float thickness_m, float coverage = 1.0f) {
  nd::combat::ArmorLayer layer;
  layer.material = material;
  layer.thickness_m = thickness_m;
  layer.coverage = coverage;
  layer.integrity = 1.0f;
  return layer;
}

nd::DamageEvent make_event(nd::BodyPartId part_id, nd::WoundType type, float energy_j,
                           float penetration, std::uint8_t tissue_layer = nd::kNoTissueLayer) {
  nd::DamageEvent event;
  event.part = part_id;
  event.type = type;
  event.energy_j = energy_j;
  event.penetration = penetration;
  event.tissue_layer = tissue_layer;
  return event;
}

nd::combat::DamageSystem make_system(nd::combat::DamageConfig config = {}) {
  return nd::combat::DamageSystem(config, &material_registry());
}

int covered_count(float coverage, std::uint64_t seed) {
  nd::combat::DamageConfig config;
  config.rng_seed = seed;
  nd::combat::DamageSystem system(config, &material_registry());

  Target target = make_target();
  nd::combat::ArmorSpec armor;
  armor.add_layer(layer_of(material_id("cloth"), 0.005f, coverage));

  int covered = 0;
  for (int i = 0; i < 200; ++i) {
    const auto result = system.apply(make_event(1, nd::WoundType::Gunshot, 60.0f, 0.4f),
                                     target.body, target.health, armor);
    if (result.covered) {
      ++covered;
    }
  }
  return covered;
}

} // namespace

// Глобальные замены new/delete: нужны для проверки «нет утечек» и «в
// горячем пути нет аллокаций». Живые аллокации считаются всегда, поэтому
// дельта корректна независимо от порядка тестов.
void* operator new(std::size_t size) {
  if (g_count_allocations) {
    ++g_allocation_count;
  }
  ++g_live_allocations;
  void* memory = std::malloc(size == 0 ? 1 : size);
  if (memory == nullptr) {
    throw std::bad_alloc();
  }
  return memory;
}

void operator delete(void* memory) noexcept {
  if (memory != nullptr) {
    --g_live_allocations;
  }
  std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept {
  ::operator delete(memory);
}

void* operator new[](std::size_t size) {
  return ::operator new(size);
}

void operator delete[](void* memory) noexcept {
  ::operator delete(memory);
}

void operator delete[](void* memory, std::size_t) noexcept {
  ::operator delete(memory);
}

TEST_CASE("damage: no armor creates a bleeding gunshot wound", "[combat][damage]") {
  using namespace nd;
  combat::DamageSystem system = make_system();
  Target target = make_target();

  const auto result =
      system.apply(make_event(1, WoundType::Gunshot, 150.0f, 0.6f), target.body, target.health);

  REQUIRE(result.status == combat::DamageStatus::Applied);
  CHECK(result.applied);
  CHECK_FALSE(result.covered);
  CHECK_FALSE(result.stopped);
  CHECK(result.energy_in_j == 150.0f);
  CHECK(result.energy_out_j == 150.0f);
  CHECK(result.penetration_out == 0.6f);
  CHECK(result.absorbed_j == 0.0f);
  CHECK(result.layers_struck == 0);

  REQUIRE(target.health.wounds.size() == 1);
  const Wound& wound = target.health.wounds[result.wound_index];
  CHECK(wound.type == WoundType::Gunshot);
  CHECK(wound.part == 1);
  CHECK(wound.depth > 0.0f);
  CHECK(wound.depth < 0.45f);
  CHECK(wound.size > 0.0f);
  CHECK(wound.bleeding > 0.0f);
  CHECK(wound.pain > 0.0f);
  CHECK(wound.infection > 0.0f);
  CHECK(wound.nerve_damage > 0.0f);
  CHECK_FALSE(wound.severed);
  CHECK(wound.tissue_layer != kNoTissueLayer);
  CHECK(result.tissue_layer == wound.tissue_layer);

  CHECK(target.health.pain > 0.0f);
  CHECK(target.health.blood < 1.0f);
}

TEST_CASE("damage: thin armor reduces energy and penetration", "[combat][damage]") {
  using namespace nd;
  combat::DamageSystem system = make_system();
  Target bare = make_target();
  Target armored = make_target();

  const auto bare_result =
      system.apply(make_event(1, WoundType::Gunshot, 150.0f, 0.6f), bare.body, bare.health);

  combat::ArmorSpec armor;
  REQUIRE(armor.add_layer(layer_of(material_id("steel_plate"), 0.001f)));
  CHECK(material_id("steel_plate") != kInvalidDef);
  const auto armored_result = system.apply(make_event(1, WoundType::Gunshot, 150.0f, 0.6f),
                                           armored.body, armored.health, armor);

  REQUIRE(bare_result.applied);
  REQUIRE(armored_result.applied);
  CHECK(armored_result.covered);
  CHECK_FALSE(armored_result.stopped);
  CHECK(armored_result.layers_struck == 1);
  CHECK(armored_result.absorbed_j > 0.0f);
  CHECK(armored_result.energy_out_j < bare_result.energy_out_j);
  CHECK(armored_result.penetration_out < bare_result.penetration_out);

  REQUIRE(armored.health.wounds.size() == 1);
  REQUIRE(bare.health.wounds.size() == 1);
  CHECK(armored.health.wounds[0].depth < bare.health.wounds[0].depth);

  // Деградация: слой поглотил энергию и потерял часть integrity.
  CHECK(armor.layers[0].integrity < 1.0f);
  CHECK(armor.layers[0].integrity > 0.0f);
  CHECK(armored_result.layers[0].struck);
  CHECK(armored_result.layers[0].absorbed_j > 0.0f);
}

TEST_CASE("damage: thick armor stops the hit with blunt trauma only", "[combat][damage]") {
  using namespace nd;
  combat::DamageSystem system = make_system();
  Target target = make_target();

  combat::ArmorSpec armor;
  REQUIRE(armor.add_layer(layer_of(material_id("steel_plate"), 0.025f)));
  const auto result = system.apply(make_event(1, WoundType::Gunshot, 150.0f, 0.9f), target.body,
                                   target.health, armor);

  REQUIRE(result.status == combat::DamageStatus::Applied);
  CHECK(result.covered);
  CHECK(result.stopped);
  CHECK(result.penetration_out == 0.0f);
  CHECK(result.absorbed_j > 0.0f);
  CHECK(result.energy_out_j < result.energy_in_j * 0.2f);
  CHECK(result.wound_type == WoundType::Blunt);

  REQUIRE(target.health.wounds.size() == 1);
  const Wound& wound = target.health.wounds[0];
  CHECK(wound.type == WoundType::Blunt);
  CHECK(wound.depth == 0.0f);
  CHECK(wound.tissue_layer == kNoTissueLayer);
  CHECK(wound.pain > 0.0f);
}

TEST_CASE("damage: stopped low-energy hit leaves no wound", "[combat][damage]") {
  using namespace nd;
  combat::DamageSystem system = make_system();
  Target target = make_target();

  combat::ArmorSpec armor;
  REQUIRE(armor.add_layer(layer_of(material_id("steel_plate"), 0.025f)));
  const auto result =
      system.apply(make_event(1, WoundType::Blunt, 4.0f, 0.2f), target.body, target.health, armor);

  CHECK(result.status == combat::DamageStatus::Stopped);
  CHECK_FALSE(result.applied);
  CHECK(result.stopped);
  CHECK(result.energy_out_j < 1.0f);
  CHECK(target.health.wounds.empty());
  CHECK(target.health.pain == 0.0f);
}

TEST_CASE("damage: layers stack from outside in", "[combat][damage]") {
  using namespace nd;
  combat::DamageSystem system = make_system();
  Target multi = make_target();
  Target single = make_target();

  combat::ArmorSpec armor;
  REQUIRE(armor.add_layer(layer_of(material_id("cloth"), 0.010f)));
  REQUIRE(armor.add_layer(layer_of(material_id("steel_plate"), 0.005f)));
  CHECK(armor.layer_count == 2);

  const auto multi_result = system.apply(make_event(1, WoundType::Gunshot, 150.0f, 0.9f),
                                         multi.body, multi.health, armor);

  combat::ArmorSpec steel_only;
  REQUIRE(steel_only.add_layer(layer_of(material_id("steel_plate"), 0.005f)));
  const auto single_result = system.apply(make_event(1, WoundType::Gunshot, 150.0f, 0.9f),
                                          single.body, single.health, steel_only);

  CHECK(multi_result.layers_struck == 2);
  CHECK(multi_result.layers[0].absorbed_j > 0.0f);
  CHECK(multi_result.layers[1].absorbed_j > 0.0f);
  CHECK(multi_result.penetration_out < single_result.penetration_out);
  CHECK(multi_result.energy_out_j < single_result.energy_out_j);
  CHECK(std::fabs((multi_result.energy_in_j - multi_result.energy_out_j) -
                  multi_result.absorbed_j) < 1e-3f);
}

TEST_CASE("damage: part coverage skips layers that do not cover the hit", "[combat][damage]") {
  using namespace nd;
  combat::DamageSystem system = make_system();
  Target target = make_target();

  combat::ArmorSpec armor;
  REQUIRE(armor.add_layer(layer_of(material_id("steel_plate"), 0.002f)));
  REQUIRE(armor.set_part_coverage(2, 0.0f)); // шлема нет — голова открыта
  CHECK(armor.part_coverage_of(2) == 0.0f);
  CHECK(armor.part_coverage_of(1) == 1.0f);
  CHECK(armor.coverage_of(0, 2) == 0.0f);
  CHECK(armor.coverage_of(0, 1) == 1.0f);

  const auto head = system.apply(make_event(2, WoundType::Gunshot, 150.0f, 0.6f), target.body,
                                 target.health, armor);
  CHECK_FALSE(head.covered);
  CHECK_FALSE(head.stopped);
  CHECK(head.energy_out_j == 150.0f);
  CHECK(head.penetration_out == 0.6f);
  CHECK(head.applied);
  CHECK(armor.layers[0].integrity == 1.0f); // голова слой не задела

  const auto torso = system.apply(make_event(1, WoundType::Gunshot, 150.0f, 0.6f), target.body,
                                  target.health, armor);
  CHECK(torso.covered);
  CHECK(torso.energy_out_j < 150.0f);
  CHECK(armor.layers[0].integrity < 1.0f);
}

TEST_CASE("damage: partial coverage is bounded and deterministic", "[combat][damage]") {
  const int half = covered_count(0.5f, 1234u);
  CHECK(half > 20);
  CHECK(half < 180);
  CHECK(half == covered_count(0.5f, 1234u)); // тот же сид — тот же счёт
  CHECK(covered_count(0.0f, 1234u) == 0);
  CHECK(covered_count(1.0f, 1234u) == 200);
}

TEST_CASE("damage: armor degrades and eventually stops protecting", "[combat][damage]") {
  using namespace nd;
  combat::DamageSystem system = make_system();
  Target target = make_target();

  combat::ArmorSpec armor;
  REQUIRE(armor.add_layer(layer_of(material_id("steel_plate"), 0.002f)));

  float previous_integrity = armor.layers[0].integrity;
  float last_energy_out = 0.0f;
  for (int i = 0; i < 300; ++i) {
    const auto result = system.apply(make_event(1, WoundType::Gunshot, 150.0f, 0.9f), target.body,
                                     target.health, armor);
    CHECK(armor.layers[0].integrity <= previous_integrity);
    previous_integrity = armor.layers[0].integrity;
    last_energy_out = result.energy_out_j;
  }

  CHECK(armor.layers[0].integrity < 1e-6f); // слой стёрт (float-денормаль < 1e-6)
  CHECK(last_energy_out > 149.0f);          // изношенный слой энергию больше не держит
  CHECK(target.health.wounds.size() <= 64);
}

TEST_CASE("damage: unknown part and zero energy are no-ops", "[combat][damage]") {
  using namespace nd;
  combat::DamageSystem system = make_system();
  Target target = make_target();

  combat::ArmorSpec armor;
  REQUIRE(armor.add_layer(layer_of(material_id("steel_plate"), 0.002f)));

  const auto missing = system.apply(make_event(999, WoundType::Gunshot, 150.0f, 0.6f), target.body,
                                    target.health, armor);
  CHECK(missing.status == combat::DamageStatus::NoBody);
  CHECK_FALSE(missing.applied);
  CHECK(target.health.wounds.empty());
  CHECK(armor.layers[0].integrity == 1.0f);

  const auto empty = system.apply(make_event(1, WoundType::Gunshot, 0.0f, 0.6f), target.body,
                                  target.health, armor);
  CHECK(empty.status == combat::DamageStatus::NoImpact);
  CHECK(target.health.wounds.empty());
  CHECK(armor.layers[0].integrity == 1.0f);
}

TEST_CASE("damage: deep gunshot severs a hand", "[combat][damage]") {
  using namespace nd;
  combat::DamageSystem system = make_system();
  Target target = make_target();

  const auto result =
      system.apply(make_event(4, WoundType::Gunshot, 150.0f, 1.0f), target.body, target.health);

  REQUIRE(result.applied);
  CHECK(result.severed);
  REQUIRE(target.health.wounds.size() == 1);
  const Wound& wound = target.health.wounds[0];
  CHECK(wound.severed);
  CHECK(wound.nerve_damage == 1.0f);
  CHECK(wound.pain >= 0.8f);
  CHECK(wound.depth > 0.0f);

  const BodyPart* hand = body::find_part(target.body, 4);
  REQUIRE(hand != nullptr);
  for (std::size_t i = 0; i < hand->tissue_count; ++i) {
    CHECK(hand->tissues[i].integrity == 0.0f);
  }
}

TEST_CASE("damage: wound capacity merges instead of growing", "[combat][damage]") {
  using namespace nd;
  combat::DamageConfig config;
  config.max_wounds = 2;
  combat::DamageSystem system = make_system(config);
  Target target = make_target();

  for (int i = 0; i < 10; ++i) {
    const auto result =
        system.apply(make_event(1, WoundType::Cut, 5.0f, 0.2f), target.body, target.health);
    CHECK(result.status == combat::DamageStatus::Applied);
    CHECK(result.wound_index < 2u);
  }
  CHECK(target.health.wounds.size() == 2);
}

TEST_CASE("damage: blunt cut penetrating map to distinct armor classes", "[combat][damage]") {
  using namespace nd;

  CHECK(combat::damage_class_of(WoundType::Blunt) == combat::DamageClass::Blunt);
  CHECK(combat::damage_class_of(WoundType::Crush) == combat::DamageClass::Blunt);
  CHECK(combat::damage_class_of(WoundType::Burn) == combat::DamageClass::Blunt);
  CHECK(combat::damage_class_of(WoundType::Cut) == combat::DamageClass::Cut);
  CHECK(combat::damage_class_of(WoundType::Bite) == combat::DamageClass::Cut);
  CHECK(combat::damage_class_of(WoundType::Acid) == combat::DamageClass::Cut);
  CHECK(combat::damage_class_of(WoundType::Stab) == combat::DamageClass::Penetrating);
  CHECK(combat::damage_class_of(WoundType::Gunshot) == combat::DamageClass::Penetrating);

  combat::DamageSystem system = make_system();
  Target cut_target = make_target();
  Target pen_target = make_target();

  // Один и тот же тканевый слой: режущий он держит, проникающий — нет.
  combat::ArmorSpec cut_armor;
  REQUIRE(cut_armor.add_layer(layer_of(material_id("cloth"), 0.010f)));
  REQUIRE(cut_armor.set_layer_factor(0, combat::DamageClass::Cut, 1.0f));
  REQUIRE(cut_armor.set_layer_factor(0, combat::DamageClass::Penetrating, 0.0f));

  combat::ArmorSpec pen_armor;
  REQUIRE(pen_armor.add_layer(layer_of(material_id("cloth"), 0.010f)));
  REQUIRE(pen_armor.set_layer_factor(0, combat::DamageClass::Cut, 1.0f));
  REQUIRE(pen_armor.set_layer_factor(0, combat::DamageClass::Penetrating, 0.0f));

  const auto cut = system.apply(make_event(1, WoundType::Cut, 100.0f, 0.5f), cut_target.body,
                                cut_target.health, cut_armor);
  const auto pen = system.apply(make_event(1, WoundType::Gunshot, 100.0f, 0.5f), pen_target.body,
                                pen_target.health, pen_armor);

  CHECK(cut.damage_class == combat::DamageClass::Cut);
  CHECK(pen.damage_class == combat::DamageClass::Penetrating);
  CHECK(cut.covered);
  CHECK(pen.covered);
  CHECK(cut.absorbed_j > 0.0f);
  CHECK(pen.absorbed_j == 0.0f); // 0.0 — слой этого класса не держит
  CHECK(cut.absorbed_j > pen.absorbed_j);
  CHECK(cut.penetration_out < pen.penetration_out);
  CHECK(cut.energy_out_j < pen.energy_out_j);
}

TEST_CASE("damage: armor class factors are validated and clamped", "[combat][damage]") {
  using namespace nd;
  combat::ArmorLayer layer = layer_of(material_id("steel_plate"), 0.005f);

  CHECK(layer.factor_of(combat::DamageClass::Blunt) == 1.0f);
  CHECK(layer.factor_of(combat::DamageClass::Cut) == 1.0f);
  CHECK(layer.factor_of(combat::DamageClass::Penetrating) == 1.0f);

  CHECK_FALSE(layer.set_factor(combat::DamageClass::Cut, std::nanf("")));
  CHECK(layer.factor_of(combat::DamageClass::Cut) == 1.0f);

  CHECK(layer.set_factor(combat::DamageClass::Penetrating, -3.0f));
  CHECK(layer.factor_of(combat::DamageClass::Penetrating) == 0.0f);

  CHECK(layer.set_factor(combat::DamageClass::Blunt, 99.0f));
  CHECK(layer.factor_of(combat::DamageClass::Blunt) == combat::kMaxClassResistanceFactor);

  combat::ArmorSpec armor;
  REQUIRE(armor.add_layer(layer));
  CHECK(armor.set_layer_factor(0, combat::DamageClass::Cut, 0.5f));
  CHECK_FALSE(armor.set_layer_factor(1, combat::DamageClass::Cut, 0.5f));
  CHECK(armor.layers[0].factor_of(combat::DamageClass::Cut) == 0.5f);
}

TEST_CASE("damage: blunt trauma fractures bone only above its threshold", "[combat][damage]") {
  using namespace nd;
  combat::DamageSystem system = make_system();

  // Слабая тупая травма: penetration мал, кость не достигнута.
  Target light = make_target();
  const auto light_result =
      system.apply(make_event(1, WoundType::Blunt, 150.0f, 0.05f), light.body, light.health);
  CHECK(light_result.applied);
  CHECK_FALSE(light_result.fracture);
  CHECK_FALSE(body::has_fracture(light.body, light.health, 1));

  // Сильная тупая: penetration проводит удар до структурного (костного) слоя.
  Target heavy = make_target();
  const auto heavy_result =
      system.apply(make_event(1, WoundType::Blunt, 150.0f, 0.6f), heavy.body, heavy.health);
  CHECK(heavy_result.applied);
  CHECK(heavy_result.fracture);
  CHECK(body::has_fracture(heavy.body, heavy.health, 1));

  // Режущая/проникающая рана до кости переломом v0.2 не считается
  // (entities::body::has_fracture смотрит только Blunt/Crush).
  Target cut = make_target();
  const auto cut_result =
      system.apply(make_event(1, WoundType::Cut, 150.0f, 0.6f), cut.body, cut.health);
  CHECK(cut_result.applied);
  CHECK_FALSE(cut_result.fracture);
  CHECK_FALSE(body::has_fracture(cut.body, cut.health, 1));
}

TEST_CASE("damage: arterial bleeding appears only above its thresholds", "[combat][damage]") {
  using namespace nd;
  combat::DamageSystem system = make_system();

  // Ниже порога penetration артерия не вскрыта, хотя энергия высокая.
  Target shallow = make_target();
  const auto shallow_result =
      system.apply(make_event(2, WoundType::Cut, 150.0f, 0.4f), shallow.body, shallow.health);
  CHECK(shallow_result.applied);
  CHECK_FALSE(shallow_result.arterial);
  REQUIRE(shallow.health.wounds.size() == 1);
  CHECK_FALSE(shallow.health.wounds[0].arterial);

  // Выше порогов penetration/энергии/глубины — артерия и усиленное кровотечение.
  Target deep = make_target();
  const auto deep_result =
      system.apply(make_event(2, WoundType::Cut, 150.0f, 0.6f), deep.body, deep.health);
  CHECK(deep_result.applied);
  CHECK(deep_result.arterial);
  REQUIRE(deep.health.wounds.size() == 1);
  CHECK(deep.health.wounds[0].arterial);
  CHECK(deep.health.wounds[0].bleeding > 0.0f);
}

TEST_CASE("damage: legacy DamageEvent fields still drive the old overloads", "[combat][damage]") {
  using namespace nd;
  combat::DamageSystem system = make_system();
  Target target = make_target();

  // Ровно те поля, которые заполняли старые вызовы: target/part/type/energy/
  // penetration/from. Новые поля (tissue_layer) остаются дефолтными.
  DamageEvent event;
  event.target = kNoEntity;
  event.part = 1;
  event.type = WoundType::Gunshot;
  event.energy_j = 150.0f;
  event.penetration = 0.6f;
  event.from = Vec3i{0, 0, 0};

  const auto no_armor = system.apply(event, target.body, target.health);
  CHECK(no_armor.status == combat::DamageStatus::Applied);
  CHECK(no_armor.applied);
  CHECK(no_armor.damage_class == combat::DamageClass::Penetrating);
  REQUIRE(target.health.wounds.size() == 1);

  // Старый overload с ArmorSpec работает как раньше: слой покрывает локацию,
  // поглощает энергию и помечается в результате.
  Target armored_target = make_target();
  combat::ArmorSpec armor;
  REQUIRE(armor.add_layer(layer_of(material_id("steel_plate"), 0.001f)));
  const auto armored = system.apply(event, armored_target.body, armored_target.health, armor);
  CHECK(armored.covered);
  CHECK(armored.absorbed_j > 0.0f);
  CHECK(armored.energy_out_j < no_armor.energy_out_j);
}

TEST_CASE("damage: hot path does not allocate and does not leak", "[combat][damage]") {
  using namespace nd;
  const std::size_t live_before = live_allocations();

  {
    combat::DamageSystem system = make_system();
    Target target = make_target();

    combat::ArmorSpec armor;
    REQUIRE(armor.add_layer(layer_of(material_id("cloth"), 0.010f)));
    REQUIRE(armor.add_layer(layer_of(material_id("steel_plate"), 0.005f)));

    g_allocation_count = 0;
    g_count_allocations = true;
    for (int i = 0; i < 2000; ++i) {
      const BodyPartId part_id = static_cast<BodyPartId>(1 + i % 5);
      system.apply(make_event(part_id, WoundType::Cut, 20.0f, 0.3f), target.body, target.health,
                   armor);
    }
    g_count_allocations = false;

    CHECK(allocation_count() == 0); // capacity ран хватает, merge не растит вектор
    CHECK(target.health.wounds.size() <= system.config().max_wounds);
  }

  CHECK(live_allocations() == live_before);
}
