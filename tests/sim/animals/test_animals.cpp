// tests/sim/animals/test_animals.cpp — животные M31-ANIMALS-01 / M32-ANIMALS-03
// (зона tests/sim/animals/**).
//
// Покрытие:
//   * feed растит tameness, зажимает в 0..1 и делает животное домашним на
//     пороге (включительно, один раз); feed снижает hunger01 на
//     amount * feed_hunger_reduction и не уводит его ниже 0;
//   * границы параметров: feed_hunger_reduction < 0/NaN → 0;
//     tame_threshold NaN/<= 0 → kDefaultTameThreshold, (0, kMinTameThreshold)
//     → kMinTameThreshold, > 1 → 1 (нулевой порог не делает всех ручными);
//   * голод растёт, при полном голоде здоровье падает, погибшее животное
//     удаляется из системы; days <= 0 — no-op;
//   * охрана: ближайший хищник в радиусе, tie-break по меньшему EntityId,
//     вне радиуса/мёртвые/не-охранники не находятся;
//   * продукция (M33-ANIMALS-04): коза даёт молоко, курица — яйца, собаки и
//     волки не дают; голодное (hunger01 >= 0.8) и слабое (health01 <= 0.3)
//     животное продукции не даёт; дробный день не даёт единиц;
//   * разведение: пара домашних одного вида (не Wolf) даёт потомка с
//     tameness01 = 0.2; отказы на не-домашних, разные виды, Wolf, голодных,
//     занятый child_id, совпадающие id и лимит max_animals; кулдаун
//     спадает в tick_day;
//   * add/remove/find, отказ на дубликат, kNoEntity, AnimalKind::Count;
//   * границы: доли зажимаются, пустая система, clear, memory_bytes;
//   * детерминизм: одинаковая история даёт одинаковое состояние;
//   * выпас (M41-ANIMALS-05): graze снижает голод только у скота
//     (Livestock + Goat/Chicken), pasture01 зажимается, голод не ниже 0;
//     AnimalPen/in_pen с включительными границами, вне загона не пасётся;
//     graze_all пасёт только скот и одним проходом;
//     скот без пастбища по-прежнему голодает в tick_day;
//   * бюджет: 1000 животных tick_day < 2 мс Debug и graze_all < 2 мс на проход.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <span>
#include <vector>

#include "animals.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::EntityId ent(std::uint32_t raw) {
  return static_cast<nd::EntityId>(raw);
}

nd::Animal make_animal(std::uint32_t raw, nd::AnimalKind kind, nd::AnimalRole role, int x = 0,
                       int y = 0, int z = 0) {
  nd::Animal animal;
  animal.id = ent(raw);
  animal.kind = kind;
  animal.role = role;
  animal.pos = nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                         static_cast<std::int16_t>(z)};
  return animal;
}

// Домашняя собака-охранник в позиции (x, y, z).
nd::Animal make_guard(std::uint32_t raw, int x = 0, int y = 0, int z = 0) {
  nd::Animal guard = make_animal(raw, nd::AnimalKind::Dog, nd::AnimalRole::Guard, x, y, z);
  guard.tame = true;
  guard.guarding = true;
  return guard;
}

bool same_animal(const nd::Animal& a, const nd::Animal& b) {
  return a.id == b.id && a.kind == b.kind && a.role == b.role && a.health01 == b.health01 &&
         a.hunger01 == b.hunger01 && a.tameness01 == b.tameness01 && a.tame == b.tame &&
         a.guarding == b.guarding && a.pos.x == b.pos.x && a.pos.y == b.pos.y && a.pos.z == b.pos.z;
}

} // namespace

TEST_CASE("sim_animals: feeding raises tameness and tames at the threshold", "[sim_animals]") {
  nd::AnimalParams params;
  params.feed_tameness_gain = 0.25f;
  params.tame_threshold = 1.0f;
  nd::AnimalSystem animals(params);

  const nd::EntityId goat = ent(1);
  REQUIRE(animals.add(make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock)));
  REQUIRE(animals.find(goat) != nullptr);
  REQUIRE_FALSE(animals.find(goat)->tame);
  REQUIRE(animals.find(goat)->tameness01 == 0.0f);

  // 2 * 0.25 = 0.5 — ещё не порог.
  REQUIRE(animals.feed(goat, 2.0f));
  REQUIRE(animals.find(goat)->tameness01 > 0.49f);
  REQUIRE(animals.find(goat)->tameness01 < 0.51f);
  REQUIRE_FALSE(animals.find(goat)->tame);

  // Ещё 0.5 — ровно порог, tame ставится.
  REQUIRE(animals.feed(goat, 2.0f));
  REQUIRE(animals.find(goat)->tameness01 == 1.0f);
  REQUIRE(animals.find(goat)->tame);

  // Выше единицы tameness не растёт и tame не снимается.
  REQUIRE(animals.feed(goat, 100.0f));
  REQUIRE(animals.find(goat)->tameness01 == 1.0f);
  REQUIRE(animals.find(goat)->tame);

  // Нет животного / не положительный корм.
  REQUIRE_FALSE(animals.feed(ent(99), 1.0f));
  REQUIRE_FALSE(animals.feed(goat, 0.0f));
  REQUIRE_FALSE(animals.feed(goat, -1.0f));
}

TEST_CASE("sim_animals: taming threshold is inclusive and one-way", "[sim_animals]") {
  nd::AnimalParams params;
  params.feed_tameness_gain = 0.5f;
  params.tame_threshold = 0.5f;

  nd::Animal below = make_animal(1, nd::AnimalKind::Dog, nd::AnimalRole::Guard);
  below.tameness01 = 0.49f;
  nd::Animal at = make_animal(2, nd::AnimalKind::Dog, nd::AnimalRole::Guard);
  at.tameness01 = 0.5f;

  nd::AnimalSystem animals(params);
  REQUIRE(animals.add(below));
  REQUIRE(animals.add(at));
  REQUIRE_FALSE(animals.find(ent(1))->tame);
  REQUIRE(animals.find(ent(2))->tame); // уже на пороге при добавлении

  REQUIRE(animals.feed(ent(1), 0.02f)); // 0.49 + 0.01 = 0.5 — граница включительно
  REQUIRE(animals.find(ent(1))->tame);
  REQUIRE(animals.find(ent(1))->tameness01 == 0.5f);
}

TEST_CASE("sim_animals: feeding lowers hunger and raises tameness", "[sim_animals]") {
  // M32-ANIMALS-03: feed = корм, а не только приручение.
  nd::AnimalParams params;
  params.feed_hunger_reduction = 0.5f; // дефолт
  params.feed_tameness_gain = 0.25f;
  params.tame_threshold = 1.0f;
  nd::AnimalSystem animals(params);

  nd::Animal goat = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  goat.hunger01 = 0.8f;
  REQUIRE(animals.add(goat));

  // 1 единица корма: голод 0.8 - 0.5 = 0.3, tameness 0 + 0.25.
  REQUIRE(animals.feed(ent(1), 1.0f));
  REQUIRE(animals.find(ent(1))->hunger01 > 0.29f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.31f);
  REQUIRE(animals.find(ent(1))->tameness01 > 0.24f);
  REQUIRE(animals.find(ent(1))->tameness01 < 0.26f);
  REQUIRE_FALSE(animals.find(ent(1))->tame);

  // Насыщение ниже нуля не уходит, tameness не выше единицы.
  REQUIRE(animals.feed(ent(1), 100.0f));
  REQUIRE(animals.find(ent(1))->hunger01 == 0.0f);
  REQUIRE(animals.find(ent(1))->tameness01 == 1.0f);
  REQUIRE(animals.find(ent(1))->tame);
}

TEST_CASE("sim_animals: feed hunger reduction can be configured and is sanitized",
          "[sim_animals]") {
  nd::AnimalParams params;
  params.feed_tameness_gain = 0.0f;
  params.feed_hunger_reduction = 0.25f;
  nd::AnimalSystem animals(params);

  nd::Animal goat = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  goat.hunger01 = 1.0f;
  REQUIRE(animals.add(goat));

  REQUIRE(animals.feed(ent(1), 2.0f)); // 1.0 - 2 * 0.25 = 0.5
  REQUIRE(animals.find(ent(1))->hunger01 > 0.49f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.51f);

  // Отрицательная/NaN доля санитизируется в 0: корм не «добавляет» голод.
  params.feed_hunger_reduction = -0.5f;
  animals.set_params(params);
  REQUIRE(animals.params().feed_hunger_reduction == 0.0f);
  REQUIRE(animals.feed(ent(1), 1.0f));
  REQUIRE(animals.find(ent(1))->hunger01 > 0.49f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.51f);
}

TEST_CASE("sim_animals: zero/NaN taming threshold does not tame everyone", "[sim_animals]") {
  // M32-ANIMALS-03: clamp01(0) = 0 раньше делал всех ручными.
  constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

  nd::AnimalParams zero;
  zero.tame_threshold = 0.0f;
  nd::AnimalSystem zero_system(zero);
  REQUIRE(zero_system.params().tame_threshold == nd::kDefaultTameThreshold);
  REQUIRE(zero_system.add(make_animal(1, nd::AnimalKind::Wolf, nd::AnimalRole::Wild)));
  REQUIRE_FALSE(zero_system.find(ent(1))->tame);
  REQUIRE(zero_system.feed(ent(1), 0.1f)); // tameness 0.1 < 0.5
  REQUIRE_FALSE(zero_system.find(ent(1))->tame);

  nd::AnimalParams negative;
  negative.tame_threshold = -1.0f;
  nd::AnimalSystem negative_system(negative);
  REQUIRE(negative_system.params().tame_threshold == nd::kDefaultTameThreshold);
  REQUIRE(negative_system.add(make_animal(1, nd::AnimalKind::Wolf, nd::AnimalRole::Wild)));
  REQUIRE_FALSE(negative_system.find(ent(1))->tame);

  nd::AnimalParams nan;
  nan.tame_threshold = kNaN;
  nd::AnimalSystem nan_system(nan);
  REQUIRE(nan_system.params().tame_threshold == nd::kDefaultTameThreshold);
  REQUIRE(nan_system.add(make_animal(1, nd::AnimalKind::Wolf, nd::AnimalRole::Wild)));
  REQUIRE_FALSE(nan_system.find(ent(1))->tame);

  // Крошечный положительный порог поднимается до минимума, а не до нуля.
  nd::AnimalParams tiny;
  tiny.tame_threshold = 0.001f;
  nd::AnimalSystem tiny_system(tiny);
  REQUIRE(tiny_system.params().tame_threshold == nd::kMinTameThreshold);
  REQUIRE(tiny_system.params().tame_threshold > 0.0f);

  nd::Animal almost = make_animal(1, nd::AnimalKind::Wolf, nd::AnimalRole::Wild);
  almost.tameness01 = 0.04f; // ниже минимума
  REQUIRE(tiny_system.add(almost));
  REQUIRE_FALSE(tiny_system.find(ent(1))->tame);

  nd::Animal at_min = make_animal(2, nd::AnimalKind::Wolf, nd::AnimalRole::Wild);
  at_min.tameness01 = 0.05f; // ровно минимум — включительно
  REQUIRE(tiny_system.add(at_min));
  REQUIRE(tiny_system.find(ent(2))->tame);

  // Порог > 1 зажимается в 1, а не остаётся недостижимым.
  nd::AnimalParams high;
  high.tame_threshold = 5.0f;
  nd::AnimalSystem high_system(high);
  REQUIRE(high_system.params().tame_threshold == 1.0f);
}

TEST_CASE("sim_animals: hunger drains health and kills", "[sim_animals]") {
  nd::AnimalParams params;
  params.hunger_per_day = 1.0f;
  params.health_loss_hungry = 0.5f;

  nd::AnimalSystem animals(params);
  REQUIRE(animals.add(make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock)));
  REQUIRE(animals.find(ent(1))->hunger01 == 0.0f);
  REQUIRE(animals.find(ent(1))->health01 == 1.0f);

  // День 1: голод 1.0, здоровье 0.5 — ещё жив.
  animals.tick_day(1.0f);
  REQUIRE(animals.find(ent(1)) != nullptr);
  REQUIRE(animals.find(ent(1))->hunger01 == 1.0f);
  REQUIRE(animals.find(ent(1))->health01 == 0.5f);

  // День 2: здоровье 0 — животное удалено.
  animals.tick_day(1.0f);
  REQUIRE(animals.find(ent(1)) == nullptr);
  REQUIRE(animals.empty());
}

TEST_CASE("sim_animals: non-positive days are a no-op", "[sim_animals]") {
  nd::AnimalSystem animals;
  REQUIRE(animals.add(make_animal(1, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock)));

  REQUIRE(animals.tick_day(0.0f) == nd::AnimalDayResult{});
  REQUIRE(animals.tick_day(-5.0f) == nd::AnimalDayResult{});
  REQUIRE(animals.find(ent(1))->hunger01 == 0.0f);
  REQUIRE(animals.find(ent(1))->health01 == 1.0f);
  REQUIRE(animals.size() == 1);
}

TEST_CASE("sim_animals: guard alert finds the nearest predator within radius", "[sim_animals]") {
  nd::AnimalParams params;
  params.guard_radius = 5.0f;
  nd::AnimalSystem animals(params);

  const nd::EntityId guard = ent(10);
  REQUIRE(animals.add(make_guard(10)));
  REQUIRE(animals.is_guard(guard));

  std::vector<nd::Animal> predators;
  predators.push_back(make_animal(3, nd::AnimalKind::Wolf, nd::AnimalRole::Wild, 4, 0, 0));
  predators.push_back(make_animal(2, nd::AnimalKind::Wolf, nd::AnimalRole::Wild, 6, 0, 0));

  // Ближайший — на дистанции 4 (сырой id 3), дальний на 6 вне радиуса.
  REQUIRE(animals.guard_alert(guard, predators) == ent(3));

  // Без хищников в радиусе — kNoEntity.
  std::vector<nd::Animal> far_only;
  far_only.push_back(make_animal(4, nd::AnimalKind::Wolf, nd::AnimalRole::Wild, 0, 7, 0));
  REQUIRE(animals.guard_alert(guard, far_only) == nd::kNoEntity);
  REQUIRE(animals.guard_alert(guard, std::span<const nd::Animal>{}) == nd::kNoEntity);
}

TEST_CASE("sim_animals: guard alert tie-breaks by raw id and skips dead", "[sim_animals]") {
  nd::AnimalParams params;
  params.guard_radius = 5.0f;
  nd::AnimalSystem animals(params);

  const nd::EntityId guard = ent(10);
  REQUIRE(animals.add(make_guard(10)));

  // Равная дистанция 3: побеждает меньший сырой id.
  std::vector<nd::Animal> tied;
  tied.push_back(make_animal(5, nd::AnimalKind::Wolf, nd::AnimalRole::Wild, -3, 0, 0));
  tied.push_back(make_animal(4, nd::AnimalKind::Wolf, nd::AnimalRole::Wild, 3, 0, 0));
  REQUIRE(animals.guard_alert(guard, tied) == ent(4));

  // Мёртвый ближе, но пропускается; охранник сам в span тоже пропускается.
  std::vector<nd::Animal> with_dead;
  nd::Animal dead = make_animal(6, nd::AnimalKind::Wolf, nd::AnimalRole::Wild, 1, 0, 0);
  dead.health01 = 0.0f;
  with_dead.push_back(dead);
  nd::Animal self_copy = make_guard(10, 0, 0, 0);
  with_dead.push_back(self_copy);
  with_dead.push_back(make_animal(7, nd::AnimalKind::Wolf, nd::AnimalRole::Wild, 2, 0, 0));
  REQUIRE(animals.guard_alert(guard, with_dead) == ent(7));

  // Не-охранник не выдаёт alert.
  REQUIRE(animals.add(make_animal(20, nd::AnimalKind::Goat, nd::AnimalRole::Livestock)));
  REQUIRE_FALSE(animals.is_guard(ent(20)));
  REQUIRE(animals.guard_alert(ent(20), with_dead) == nd::kNoEntity);

  // Охранник без guarding — тоже нет alert.
  nd::Animal idle = make_guard(30);
  idle.guarding = false;
  REQUIRE(animals.add(idle));
  REQUIRE_FALSE(animals.is_guard(ent(30)));
  REQUIRE(animals.guard_alert(ent(30), with_dead) == nd::kNoEntity);
}

TEST_CASE("sim_animals: add/remove/find and boundaries", "[sim_animals]") {
  nd::AnimalSystem animals;

  // Невалидные записи.
  REQUIRE_FALSE(animals.add(nd::Animal{})); // id == kNoEntity
  nd::Animal counted = make_animal(1, nd::AnimalKind::Count, nd::AnimalRole::Wild);
  REQUIRE_FALSE(animals.add(counted));
  nd::Animal out_of_range = make_animal(1, static_cast<nd::AnimalKind>(99), nd::AnimalRole::Wild);
  REQUIRE_FALSE(animals.add(out_of_range));

  // Дубликат id отклоняется.
  REQUIRE(animals.add(make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock)));
  REQUIRE_FALSE(animals.add(make_animal(1, nd::AnimalKind::Dog, nd::AnimalRole::Guard)));

  // Доли зажимаются в 0..1; tameness на пороге сразу делает животное домашним.
  nd::Animal wild = make_animal(2, nd::AnimalKind::Wolf, nd::AnimalRole::Wild);
  wild.health01 = 2.0f;
  wild.hunger01 = -1.0f;
  wild.tameness01 = 5.0f;
  REQUIRE(animals.add(wild));
  REQUIRE(animals.find(ent(2))->health01 == 1.0f);
  REQUIRE(animals.find(ent(2))->hunger01 == 0.0f);
  REQUIRE(animals.find(ent(2))->tameness01 == 1.0f);
  REQUIRE(animals.find(ent(2))->tame);

  REQUIRE(animals.size() == 2);
  REQUIRE_FALSE(animals.empty());
  REQUIRE(animals.memory_bytes() >= 2 * sizeof(nd::Animal));

  REQUIRE(animals.remove(ent(1)));
  REQUIRE(animals.find(ent(1)) == nullptr);
  REQUIRE_FALSE(animals.remove(ent(1)));
  REQUIRE(animals.size() == 1);

  animals.clear();
  REQUIRE(animals.empty());
  REQUIRE(animals.size() == 0);
  REQUIRE(animals.find(ent(2)) == nullptr);
}

TEST_CASE("sim_animals: milk and eggs depend on kind and condition", "[sim_animals]") {
  nd::AnimalParams params;
  params.hunger_per_day = 0.0f; // состояние не меняется между днями
  params.health_loss_hungry = 0.0f;
  nd::AnimalSystem animals(params);

  // Сытые и здоровые на границах включительно по условиям продукции.
  nd::Animal goat = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  goat.hunger01 = 0.79f;
  goat.health01 = 0.31f;
  REQUIRE(animals.add(goat));

  nd::Animal chicken = make_animal(2, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock);
  chicken.hunger01 = 0.0f;
  chicken.health01 = 0.31f;
  REQUIRE(animals.add(chicken));

  // Голодная коза и слабая курица продукции не дают.
  nd::Animal hungry_goat = make_animal(3, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  hungry_goat.hunger01 = 0.8f;
  REQUIRE(animals.add(hungry_goat));

  nd::Animal weak_chicken = make_animal(4, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock);
  weak_chicken.health01 = 0.3f;
  REQUIRE(animals.add(weak_chicken));

  // Собаки и волки не производят ничего.
  REQUIRE(animals.add(make_guard(5)));
  nd::Animal wolf = make_animal(6, nd::AnimalKind::Wolf, nd::AnimalRole::Wild);
  wolf.tame = true;
  REQUIRE(animals.add(wolf));

  const nd::AnimalDayResult day = animals.tick_day(1.0f);
  REQUIRE(day.milk == 1);
  REQUIRE(day.eggs == 1);
  REQUIRE(day.births == 0);

  // Дробный день единиц не даёт.
  REQUIRE(animals.tick_day(0.5f) == nd::AnimalDayResult{});

  // Два дня — две единицы с каждого подходящего животного.
  const nd::AnimalDayResult two_days = animals.tick_day(2.0f);
  REQUIRE(two_days.milk == 2);
  REQUIRE(two_days.eggs == 2);
}

TEST_CASE("sim_animals: hunger grown during the tick suppresses production", "[sim_animals]") {
  nd::AnimalParams params;
  params.hunger_per_day = 0.25f;
  nd::AnimalSystem animals(params);

  nd::Animal goat = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  goat.hunger01 = 0.6f; // 0.6 + 0.25 = 0.85 >= 0.8 после дня
  REQUIRE(animals.add(goat));

  nd::Animal chicken = make_animal(2, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock);
  chicken.hunger01 = 0.0f; // 0.25 < 0.8 — яйца остаются
  REQUIRE(animals.add(chicken));

  const nd::AnimalDayResult day = animals.tick_day(1.0f);
  REQUIRE(day.milk == 0);
  REQUIRE(day.eggs == 1);
}

TEST_CASE("sim_animals: breed creates a child and enforces cooldown", "[sim_animals]") {
  nd::AnimalParams params;
  params.hunger_per_day = 0.0f;
  params.breed_cooldown_days = 2.0f;
  params.breed_hunger_max = 0.5f;
  nd::AnimalSystem animals(params);

  nd::Animal goat_a = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock, 3, 4, 5);
  goat_a.tame = true;
  goat_a.hunger01 = 0.5f;
  nd::Animal goat_b = make_animal(2, nd::AnimalKind::Goat, nd::AnimalRole::Livestock, 7, 8, 9);
  goat_b.tame = true;
  goat_b.hunger01 = 0.5f;
  REQUIRE(animals.add(goat_a));
  REQUIRE(animals.add(goat_b));

  REQUIRE(animals.breed(ent(1), ent(2), ent(3)));
  REQUIRE(animals.size() == 3);

  const nd::Animal* child = animals.find(ent(3));
  REQUIRE(child != nullptr);
  REQUIRE(child->kind == nd::AnimalKind::Goat);
  REQUIRE(child->role == nd::AnimalRole::Livestock);
  REQUIRE(child->tameness01 == nd::kAnimalChildTameness01);
  REQUIRE_FALSE(child->tame);
  REQUIRE(child->health01 == 1.0f);
  REQUIRE(child->hunger01 == 0.0f);
  REQUIRE((child->pos.x == 3 && child->pos.y == 4 && child->pos.z == 5));
  REQUIRE(child->breed_cooldown_days == 0.0f);

  // Оба родителя получили кулдаун; сразу повторно разводить нельзя.
  REQUIRE(animals.find(ent(1))->breed_cooldown_days == 2.0f);
  REQUIRE(animals.find(ent(2))->breed_cooldown_days == 2.0f);
  REQUIRE_FALSE(animals.breed(ent(1), ent(2), ent(4)));

  // Один день — кулдаун 1, ещё нельзя; второй день — 0, снова можно.
  REQUIRE(animals.tick_day(1.0f).births == 0);
  REQUIRE(animals.find(ent(1))->breed_cooldown_days == 1.0f);
  REQUIRE_FALSE(animals.breed(ent(1), ent(2), ent(4)));
  REQUIRE(animals.tick_day(1.0f).births == 0);
  REQUIRE(animals.find(ent(1))->breed_cooldown_days == 0.0f);
  REQUIRE(animals.breed(ent(1), ent(2), ent(4)));
}

TEST_CASE("sim_animals: breed rejects invalid pairs", "[sim_animals]") {
  nd::AnimalParams params;
  params.hunger_per_day = 0.0f;
  params.breed_cooldown_days = 0.0f;
  params.breed_hunger_max = 0.5f;
  nd::AnimalSystem animals(params);

  nd::Animal goat_a = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  goat_a.tame = true;
  nd::Animal goat_b = make_animal(2, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  goat_b.tame = true;
  nd::Animal wild_goat = make_animal(3, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  nd::Animal chicken = make_animal(4, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock);
  chicken.tame = true;
  nd::Animal wolf_a = make_animal(5, nd::AnimalKind::Wolf, nd::AnimalRole::Wild);
  wolf_a.tame = true;
  nd::Animal wolf_b = make_animal(6, nd::AnimalKind::Wolf, nd::AnimalRole::Wild);
  wolf_b.tame = true;
  nd::Animal hungry_goat = make_animal(7, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  hungry_goat.tame = true;
  hungry_goat.hunger01 = 0.51f; // выше breed_hunger_max

  REQUIRE(animals.add(goat_a));
  REQUIRE(animals.add(goat_b));
  REQUIRE(animals.add(wild_goat));
  REQUIRE(animals.add(chicken));
  REQUIRE(animals.add(wolf_a));
  REQUIRE(animals.add(wolf_b));
  REQUIRE(animals.add(hungry_goat));

  REQUIRE_FALSE(animals.breed(ent(1), ent(1), ent(10))); // одинаковые родители
  REQUIRE_FALSE(animals.breed(nd::kNoEntity, ent(2), ent(10)));
  REQUIRE_FALSE(animals.breed(ent(1), ent(2), nd::kNoEntity));
  REQUIRE_FALSE(animals.breed(ent(1), ent(3), ent(10)));  // второй не домашний
  REQUIRE_FALSE(animals.breed(ent(1), ent(4), ent(10)));  // разные виды
  REQUIRE_FALSE(animals.breed(ent(5), ent(6), ent(10)));  // Wolf не разводится
  REQUIRE_FALSE(animals.breed(ent(1), ent(7), ent(10)));  // голодный родитель
  REQUIRE_FALSE(animals.breed(ent(1), ent(99), ent(10))); // нет второго родителя
  REQUIRE_FALSE(animals.breed(ent(1), ent(2), ent(1)));   // child_id занят
  REQUIRE(animals.breed(ent(1), ent(2), ent(10)));
  REQUIRE(animals.find(ent(10))->kind == nd::AnimalKind::Goat);
}

TEST_CASE("sim_animals: breed respects max_animals", "[sim_animals]") {
  nd::AnimalParams params;
  params.hunger_per_day = 0.0f;
  params.breed_cooldown_days = 0.0f;
  params.max_animals = 3;
  nd::AnimalSystem animals(params);

  nd::Animal goat_a = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  goat_a.tame = true;
  nd::Animal goat_b = make_animal(2, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  goat_b.tame = true;
  REQUIRE(animals.add(goat_a));
  REQUIRE(animals.add(goat_b));

  REQUIRE(animals.breed(ent(1), ent(2), ent(3))); // 2 -> 3, лимит достигнут
  REQUIRE(animals.size() == 3);
  REQUIRE_FALSE(animals.breed(ent(1), ent(2), ent(4)));

  nd::AnimalParams no_breeding;
  no_breeding.max_animals = 0;
  animals.set_params(no_breeding);
  REQUIRE_FALSE(animals.breed(ent(1), ent(2), ent(5)));

  // Собачья пара разрешена (не Wolf), потомок-охранник получает роль Guard.
  nd::AnimalParams dog_params;
  dog_params.hunger_per_day = 0.0f;
  dog_params.breed_cooldown_days = 0.0f;
  dog_params.max_animals = 10;
  nd::AnimalSystem dogs(dog_params);
  nd::Animal dog_a = make_animal(1, nd::AnimalKind::Dog, nd::AnimalRole::Guard);
  dog_a.tame = true;
  nd::Animal dog_b = make_animal(2, nd::AnimalKind::Dog, nd::AnimalRole::Guard);
  dog_b.tame = true;
  REQUIRE(dogs.add(dog_a));
  REQUIRE(dogs.add(dog_b));
  REQUIRE(dogs.breed(ent(1), ent(2), ent(3)));
  REQUIRE(dogs.find(ent(3))->role == nd::AnimalRole::Guard);
}

TEST_CASE("sim_animals: identical histories produce identical state", "[sim_animals]") {
  const auto build = [] {
    nd::AnimalParams params;
    params.hunger_per_day = 0.3f;
    params.health_loss_hungry = 0.2f;
    params.feed_tameness_gain = 0.4f;
    nd::AnimalSystem animals(params);
    for (std::uint32_t i = 0; i < 20; ++i) {
      nd::Animal animal = make_animal(100 + i, nd::AnimalKind::Goat, nd::AnimalRole::Livestock,
                                      static_cast<int>(i % 5), static_cast<int>(i / 5), 0);
      animal.hunger01 = static_cast<float>(i % 4) * 0.25f;
      animals.add(animal);
      if (i % 3 == 0) {
        animals.feed(animal.id, 0.75f);
      }
    }
    animals.tick_day(1.5f);
    return animals;
  };

  const nd::AnimalSystem first = build();
  const nd::AnimalSystem second = build();
  REQUIRE(first.size() == second.size());
  for (std::size_t i = 0; i < first.size(); ++i) {
    REQUIRE(same_animal(first.animals()[i], second.animals()[i]));
  }
}

TEST_CASE("sim_animals: grazing lowers hunger for livestock only", "[sim_animals]") {
  // M41-ANIMALS-05: пасётся только скот (Livestock + Goat/Chicken).
  nd::AnimalParams params;
  params.hunger_per_day = 0.0f; // состояние меняет только graze
  nd::AnimalSystem animals(params);

  nd::Animal goat = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  goat.hunger01 = 0.5f;
  REQUIRE(animals.add(goat));

  nd::Animal chicken = make_animal(2, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock);
  chicken.hunger01 = 0.5f;
  REQUIRE(animals.add(chicken));

  nd::Animal dog = make_guard(3); // Dog/Guard
  dog.hunger01 = 0.5f;
  REQUIRE(animals.add(dog));

  nd::Animal wolf = make_animal(4, nd::AnimalKind::Wolf, nd::AnimalRole::Wild);
  wolf.hunger01 = 0.5f;
  REQUIRE(animals.add(wolf));

  // Вид исключён из выпаса, даже если роль Livestock.
  nd::Animal dog_livestock = make_animal(5, nd::AnimalKind::Dog, nd::AnimalRole::Livestock);
  dog_livestock.hunger01 = 0.5f;
  REQUIRE(animals.add(dog_livestock));

  // Скот в нетипичной роли (не Livestock) не пасётся.
  nd::Animal goat_guard = make_animal(6, nd::AnimalKind::Goat, nd::AnimalRole::Guard);
  goat_guard.hunger01 = 0.5f;
  REQUIRE(animals.add(goat_guard));

  // Полное пастбище: 0.5 - 0.2 = 0.3.
  REQUIRE(animals.graze(ent(1), 1.0f));
  REQUIRE(animals.find(ent(1))->hunger01 > 0.29f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.31f);

  // Половина пастбища: 0.5 - 0.5 * 0.2 = 0.4.
  REQUIRE(animals.graze(ent(2), 0.5f));
  REQUIRE(animals.find(ent(2))->hunger01 > 0.39f);
  REQUIRE(animals.find(ent(2))->hunger01 < 0.41f);

  // pasture01 > 1 зажимается в 1: снова -0.2.
  REQUIRE(animals.graze(ent(1), 100.0f));
  REQUIRE(animals.find(ent(1))->hunger01 > 0.09f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.11f);

  // Не-скот: false, состояние не меняется.
  REQUIRE_FALSE(animals.graze(ent(3), 1.0f));
  REQUIRE(animals.find(ent(3))->hunger01 == 0.5f);
  REQUIRE_FALSE(animals.graze(ent(4), 1.0f));
  REQUIRE(animals.find(ent(4))->hunger01 == 0.5f);
  REQUIRE_FALSE(animals.graze(ent(5), 1.0f));
  REQUIRE(animals.find(ent(5))->hunger01 == 0.5f);
  REQUIRE_FALSE(animals.graze(ent(6), 1.0f));
  REQUIRE(animals.find(ent(6))->hunger01 == 0.5f);

  // Нет животного, нулевое/отрицательное/NaN пастбище — false.
  REQUIRE_FALSE(animals.graze(ent(99), 1.0f));
  REQUIRE_FALSE(animals.graze(ent(2), 0.0f));
  REQUIRE_FALSE(animals.graze(ent(2), -1.0f));
  REQUIRE_FALSE(animals.graze(ent(2), std::numeric_limits<float>::quiet_NaN()));
  REQUIRE(animals.find(ent(2))->hunger01 > 0.39f);
  REQUIRE(animals.find(ent(2))->hunger01 < 0.41f);

  // Ниже нуля голод не уходит.
  nd::Animal starving = make_animal(7, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  starving.hunger01 = 0.05f;
  REQUIRE(animals.add(starving));
  REQUIRE(animals.graze(ent(7), 1.0f));
  REQUIRE(animals.find(ent(7))->hunger01 == 0.0f);
  REQUIRE(animals.graze(ent(7), 1.0f)); // уже нулевой голод — всё равно успех
  REQUIRE(animals.find(ent(7))->hunger01 == 0.0f);

  // graze_all — тот же эффект одним проходом, только для скота.
  nd::AnimalSystem herd;
  nd::Animal herd_goat = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  herd_goat.hunger01 = 0.5f;
  nd::Animal herd_chicken = make_animal(2, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock);
  herd_chicken.hunger01 = 0.5f;
  nd::Animal herd_dog = make_guard(3);
  herd_dog.hunger01 = 0.5f;
  REQUIRE(herd.add(herd_goat));
  REQUIRE(herd.add(herd_chicken));
  REQUIRE(herd.add(herd_dog));

  REQUIRE(herd.graze_all(1.0f) == 2);
  REQUIRE(herd.find(ent(1))->hunger01 > 0.29f);
  REQUIRE(herd.find(ent(1))->hunger01 < 0.31f);
  REQUIRE(herd.find(ent(2))->hunger01 > 0.29f);
  REQUIRE(herd.find(ent(2))->hunger01 < 0.31f);
  REQUIRE(herd.find(ent(3))->hunger01 == 0.5f);
  REQUIRE(herd.graze_all(0.0f) == 0);
}

TEST_CASE("sim_animals: pen bounds are inclusive and stop grazing outside", "[sim_animals]") {
  // M41-ANIMALS-05: загон ограничивает выпас.
  const nd::AnimalPen pen{nd::Vec3i{0, 0, 0}, nd::Vec3i{4, 4, 1}};
  REQUIRE(pen.contains(nd::Vec3i{0, 0, 0}));
  REQUIRE(pen.contains(nd::Vec3i{4, 4, 1})); // верхняя граница включительна
  REQUIRE(pen.contains(nd::Vec3i{2, 2, 1}));
  REQUIRE_FALSE(pen.contains(nd::Vec3i{-1, 0, 0}));
  REQUIRE_FALSE(pen.contains(nd::Vec3i{5, 0, 0}));
  REQUIRE_FALSE(pen.contains(nd::Vec3i{0, 5, 0}));
  REQUIRE_FALSE(pen.contains(nd::Vec3i{0, 0, 2}));
  REQUIRE(nd::in_pen(nd::Vec3i{3, 3, 0}, pen));
  REQUIRE_FALSE(nd::in_pen(nd::Vec3i{3, 3, 2}, pen));

  // Вырожденный загон — ровно один тайл.
  const nd::AnimalPen single{nd::Vec3i{7, 7, 7}, nd::Vec3i{7, 7, 7}};
  REQUIRE(single.contains(nd::Vec3i{7, 7, 7}));
  REQUIRE_FALSE(single.contains(nd::Vec3i{8, 7, 7}));

  // Перевёрнутые границы делают загон пустым.
  const nd::AnimalPen inverted{nd::Vec3i{5, 0, 0}, nd::Vec3i{0, 0, 0}};
  REQUIRE_FALSE(inverted.contains(nd::Vec3i{2, 0, 0}));

  nd::AnimalParams params;
  params.hunger_per_day = 0.0f;
  nd::AnimalSystem animals(params);
  nd::Animal inside = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock, 2, 2, 1);
  inside.hunger01 = 0.6f;
  nd::Animal outside = make_animal(2, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock, 9, 2, 1);
  outside.hunger01 = 0.6f;
  REQUIRE(animals.add(inside));
  REQUIRE(animals.add(outside));

  REQUIRE(animals.graze(ent(1), 1.0f, pen));
  REQUIRE(animals.find(ent(1))->hunger01 > 0.39f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.41f);

  REQUIRE_FALSE(animals.graze(ent(2), 1.0f, pen));
  REQUIRE(animals.find(ent(2))->hunger01 == 0.6f);

  // graze_all с загоном пасёт только животное внутри границ.
  REQUIRE(animals.graze_all(0.5f, pen) == 1);
  REQUIRE(animals.find(ent(1))->hunger01 > 0.29f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.31f);
  REQUIRE(animals.find(ent(2))->hunger01 == 0.6f);

  // Нет животного — false независимо от загона.
  REQUIRE_FALSE(animals.graze(ent(99), 1.0f, pen));
}

TEST_CASE("sim_animals: livestock without pasture still starves", "[sim_animals]") {
  // M41-ANIMALS-05: выпас — отдельный вызов, tick_day без пастбища не меняется.
  nd::AnimalParams params;
  params.hunger_per_day = 0.5f;
  nd::AnimalSystem animals(params);

  nd::Animal goat = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock, 20, 20, 0);
  REQUIRE(animals.add(goat));

  const nd::AnimalPen pen{nd::Vec3i{0, 0, 0}, nd::Vec3i{4, 4, 1}};
  REQUIRE_FALSE(animals.graze(ent(1), 1.0f, pen)); // вне загона
  REQUIRE(animals.find(ent(1))->hunger01 == 0.0f);

  animals.tick_day(1.0f); // голод как раньше: +0.5
  REQUIRE(animals.find(ent(1))->hunger01 > 0.49f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.51f);
}

TEST_CASE("sim_animals: 1000 animals tick_day under 2 ms", "[sim_animals][perf]") {
  constexpr std::uint32_t kAnimals = 1000;
  constexpr std::uint32_t kDays = 20;
  constexpr double kBudgetMsPerDay = 2.0;

  nd::AnimalParams params;
  params.hunger_per_day = 0.01f;    // за 21 день голод не достигает 1
  params.health_loss_hungry = 0.1f; // животные не гибнут в сценарии
  nd::AnimalSystem animals(params);
  for (std::uint32_t i = 0; i < kAnimals; ++i) {
    REQUIRE(animals.add(make_animal(1000 + i, nd::AnimalKind::Goat, nd::AnimalRole::Livestock,
                                    static_cast<int>(i % 32), static_cast<int>((i / 32) % 32),
                                    static_cast<int>(i / 1024))));
  }

  animals.tick_day(1.0f); // прогрев

  const auto start = std::chrono::steady_clock::now();
  for (std::uint32_t day = 1; day <= kDays; ++day) {
    animals.tick_day(1.0f);
  }
  const double elapsed_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  const double per_day_ms = elapsed_ms / static_cast<double>(kDays);

  REQUIRE(animals.size() == kAnimals);
  std::printf("sim_animals perf: %.3f ms/day (%u animals)\n", per_day_ms,
              static_cast<unsigned>(kAnimals));
  REQUIRE(per_day_ms < kBudgetMsPerDay);
}

TEST_CASE("sim_animals: 1000 animals graze under 2 ms", "[sim_animals][perf]") {
  // M41-ANIMALS-05: выпас всего стада одним проходом укладывается в бюджет.
  constexpr std::uint32_t kAnimals = 1000;
  constexpr std::uint32_t kPasses = 50;
  constexpr double kBudgetMsPerPass = 2.0;

  nd::AnimalSystem animals;
  for (std::uint32_t i = 0; i < kAnimals; ++i) {
    nd::Animal goat = make_animal(2000 + i, nd::AnimalKind::Goat, nd::AnimalRole::Livestock,
                                  static_cast<int>(i % 32), static_cast<int>((i / 32) % 32), 0);
    goat.hunger01 = 0.5f;
    REQUIRE(animals.add(goat));
  }

  REQUIRE(animals.graze_all(0.5f) == kAnimals); // прогрев

  const auto start = std::chrono::steady_clock::now();
  for (std::uint32_t pass = 0; pass < kPasses; ++pass) {
    animals.graze_all(1.0f);
  }
  const double elapsed_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  const double per_pass_ms = elapsed_ms / static_cast<double>(kPasses);

  std::printf("sim_animals perf: %.3f ms/pass graze_all (%u animals)\n", per_pass_ms,
              static_cast<unsigned>(kAnimals));
  REQUIRE(per_pass_ms < kBudgetMsPerPass);
}
