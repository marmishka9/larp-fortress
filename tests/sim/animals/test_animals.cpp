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
//   * продукция (M33-ANIMALS-04, M47-ANIMALS-01): коза даёт молоко, курица —
//     яйца, собаки и волки не дают; продукцию даёт только tame && fed_today &&
//     covered && hunger01 < 0.8 && health01 > 0.3; feed() выставляет
//     fed_today, tick_day сбрасывает его после выдачи; без кормления продукции
//     0; 1 корм = 1 продукт; дробный день единиц не даёт;
//   * корм стада и покрытие пастухами (M47-ANIMALS-01, D-012/D-013):
//     herd_feed_units_per_day: 4 покрытых + 2 собаки -> 2; 4 непокрытых -> 2;
//     пустое стадо/NaN/отрицательные доли -> 0; coverage = min(livestock,
//     herders * 8) первыми по сырому id (собаки не входят); пасётся,
//     плодится и даёт продукцию только покрытый скот; graze(0.8) при
//     hunger/graze 0.25 даёт net +0.05 голода/сутки; загон вне границ
//     обнуляет pasture01 (D-001);
//   * разведение: пара домашних одного вида (не Wolf) даёт потомка с
//     tameness01 = 0.2; отказы на не-домашних, разные виды, Wolf, голодных,
//     занятый child_id, совпадающие id и лимит max_animals; кулдаун
//     спадает в tick_day;
//   * add/remove/find, отказ на дубликат, kNoEntity, AnimalKind::Count;
//   * границы: доли зажимаются, пустая система, clear, memory_bytes;
//   * детерминизм: одинаковая история даёт одинаковое состояние;
//   * выпас (M41-ANIMALS-05, семантика M44-ANIMALS-06): graze/graze_all только
//     устанавливают Animal::pasture01 (0..1) и не трогают голод; tick_day
//     снимает graze_hunger_per_day * pasture01 за день; pasture01 зажимается,
//     p == 0 сбрасывает пастбище; пасётся только скот (Livestock + Goat/
//     Chicken), собаки и волки — false;
//     AnimalPen/in_pen с включительными границами, перевёрнутый загон пуст;
//     graze с загоном отказывает животному вне границ, graze_all — одним
//     проходом;
//   * санитизация graze_hunger_per_day >= hunger_per_day и инвариант выживания:
//     30 дней полного пастбища без feed — скот жив и даёт продукт, без
//     пастбища (и на половине пастбища) — голодает и гибнет;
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
         a.hunger01 == b.hunger01 && a.pasture01 == b.pasture01 && a.tameness01 == b.tameness01 &&
         a.breed_cooldown_days == b.breed_cooldown_days && a.tame == b.tame &&
         a.guarding == b.guarding && a.fed_today == b.fed_today && a.covered == b.covered &&
         a.pos.x == b.pos.x && a.pos.y == b.pos.y && a.pos.z == b.pos.z;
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

  // pasture01 зажимается в 0..1 и остаётся нулевым у не-скота (M44-ANIMALS-06).
  nd::Animal grassy = make_animal(3, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  grassy.pasture01 = 5.0f;
  REQUIRE(animals.add(grassy));
  REQUIRE(animals.find(ent(3))->pasture01 == 1.0f);

  nd::Animal dog_with_pasture = make_animal(4, nd::AnimalKind::Dog, nd::AnimalRole::Guard);
  dog_with_pasture.pasture01 = 1.0f;
  REQUIRE(animals.add(dog_with_pasture));
  REQUIRE(animals.find(ent(4))->pasture01 == 0.0f);

  REQUIRE(animals.size() == 4);
  REQUIRE_FALSE(animals.empty());
  REQUIRE(animals.memory_bytes() >= 4 * sizeof(nd::Animal));

  REQUIRE(animals.remove(ent(1)));
  REQUIRE(animals.find(ent(1)) == nullptr);
  REQUIRE_FALSE(animals.remove(ent(1)));
  REQUIRE(animals.size() == 3);

  animals.clear();
  REQUIRE(animals.empty());
  REQUIRE(animals.size() == 0);
  REQUIRE(animals.find(ent(2)) == nullptr);
}

TEST_CASE("sim_animals: milk and eggs depend on kind and condition", "[sim_animals]") {
  nd::AnimalParams params;
  params.hunger_per_day = 0.0f; // состояние не меняется между днями
  params.health_loss_hungry = 0.0f;
  params.feed_hunger_reduction = 0.5f;
  nd::AnimalSystem animals(params);

  // Сытые, приручённые и кормлённые в эти сутки на границах условий продукции.
  nd::Animal goat = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  goat.hunger01 = 0.79f;
  goat.health01 = 0.31f;
  goat.tame = true;
  REQUIRE(animals.add(goat));

  nd::Animal chicken = make_animal(2, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock);
  chicken.hunger01 = 0.0f;
  chicken.health01 = 0.31f;
  chicken.tame = true;
  REQUIRE(animals.add(chicken));

  // Голодная (hunger01 >= 0.8 после кормления) коза и слабая курица продукции
  // не дают даже сытыми/кормлёнными.
  nd::Animal hungry_goat = make_animal(3, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  hungry_goat.hunger01 = 1.0f; // feed 0.2 -> 0.9 >= 0.8
  hungry_goat.tame = true;
  REQUIRE(animals.add(hungry_goat));

  nd::Animal weak_chicken = make_animal(4, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock);
  weak_chicken.health01 = 0.3f; // граница не включительна
  weak_chicken.tame = true;
  REQUIRE(animals.add(weak_chicken));

  // Собаки и волки не производят ничего даже приручёнными и кормлёнными.
  nd::Animal dog = make_guard(5);
  REQUIRE(animals.add(dog));
  nd::Animal wolf = make_animal(6, nd::AnimalKind::Wolf, nd::AnimalRole::Wild);
  wolf.tame = true;
  REQUIRE(animals.add(wolf));

  // Без кормления продукции 0, хотя все условия кроме fed_today выполнены.
  REQUIRE(animals.tick_day(1.0f) == nd::AnimalDayResult{});

  // Кормим: 1 порция -> 1 продукт, fed_today сбрасывается после выдачи.
  REQUIRE(animals.feed(ent(1), 1.0f));
  REQUIRE(animals.feed(ent(2), 1.0f));
  REQUIRE(animals.feed(ent(3), 0.2f));
  REQUIRE(animals.feed(ent(4), 1.0f));
  REQUIRE(animals.feed(ent(5), 1.0f));
  REQUIRE(animals.feed(ent(6), 1.0f));
  REQUIRE(animals.find(ent(1))->fed_today);
  REQUIRE(animals.find(ent(2))->fed_today);

  const nd::AnimalDayResult day = animals.tick_day(1.0f);
  REQUIRE(day.milk == 1);
  REQUIRE(day.eggs == 1);
  REQUIRE(day.births == 0);
  // Флаг сброшен у всех, в том числе у не давших продукцию.
  for (const nd::Animal& animal : animals.animals()) {
    REQUIRE_FALSE(animal.fed_today);
  }

  // Без нового кормления следующая сутки продукции не дают.
  REQUIRE(animals.tick_day(1.0f) == nd::AnimalDayResult{});

  // Дробный день единиц не даёт даже при fed_today.
  REQUIRE(animals.feed(ent(1), 1.0f));
  REQUIRE(animals.feed(ent(2), 1.0f));
  REQUIRE(animals.tick_day(0.5f) == nd::AnimalDayResult{});
  REQUIRE_FALSE(animals.find(ent(1))->fed_today);

  // Два дня — две единицы с каждого покормленного подходящего животного.
  REQUIRE(animals.feed(ent(1), 1.0f));
  REQUIRE(animals.feed(ent(2), 1.0f));
  const nd::AnimalDayResult two_days = animals.tick_day(2.0f);
  REQUIRE(two_days.milk == 2);
  REQUIRE(two_days.eggs == 2);
}

TEST_CASE("sim_animals: hunger grown during the tick suppresses production", "[sim_animals]") {
  nd::AnimalParams params;
  params.hunger_per_day = 0.25f;
  params.feed_hunger_reduction = 0.5f;
  nd::AnimalSystem animals(params);

  nd::Animal goat = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  goat.hunger01 = 0.6f; // 0.6 + 0.25 = 0.85 >= 0.8 после дня
  goat.tame = true;
  REQUIRE(animals.add(goat));

  nd::Animal chicken = make_animal(2, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock);
  chicken.hunger01 = 0.0f; // 0.25 < 0.8 — яйца остаются
  chicken.tame = true;
  REQUIRE(animals.add(chicken));

  REQUIRE(animals.feed(ent(1), 0.01f)); // fed_today, голод ~0.595 + 0.25 = 0.845
  REQUIRE(animals.feed(ent(2), 0.01f));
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

TEST_CASE("sim_animals: grazing sets pasture and tick_day drains hunger once", "[sim_animals]") {
  // M44-ANIMALS-06: graze — установка пастбища, голод меняет только tick_day
  // (один раз за день), а не каждый вызов graze.
  nd::AnimalParams params;
  params.hunger_per_day = 0.0f;       // в этом тесте голод двигает только выпас
  params.graze_hunger_per_day = 0.2f; // >= hunger_per_day, поэтому остаётся 0.2
  nd::AnimalSystem animals(params);
  REQUIRE(animals.params().graze_hunger_per_day == 0.2f);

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

  // graze только назначает пастбище: голод сразу не меняется.
  REQUIRE(animals.graze(ent(1), 1.0f));
  REQUIRE(animals.find(ent(1))->pasture01 == 1.0f);
  REQUIRE(animals.find(ent(1))->hunger01 == 0.5f);

  REQUIRE(animals.graze(ent(2), 0.5f));
  REQUIRE(animals.find(ent(2))->pasture01 == 0.5f);
  REQUIRE(animals.find(ent(2))->hunger01 == 0.5f);

  // pasture01 > 1 зажимается в 1 (повторный вызов — тоже только установка).
  REQUIRE(animals.graze(ent(1), 100.0f));
  REQUIRE(animals.find(ent(1))->pasture01 == 1.0f);
  REQUIRE(animals.find(ent(1))->hunger01 == 0.5f);

  // Один день: 0.5 - 1.0 * 0.2 = 0.3 у козы, 0.5 - 0.5 * 0.2 = 0.4 у курицы.
  animals.tick_day(1.0f);
  REQUIRE(animals.find(ent(1))->hunger01 > 0.29f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.31f);
  REQUIRE(animals.find(ent(2))->hunger01 > 0.39f);
  REQUIRE(animals.find(ent(2))->hunger01 < 0.41f);

  // Пастбище сохраняется между днями: второй день снова снимает ту же ставку.
  animals.tick_day(1.0f);
  REQUIRE(animals.find(ent(1))->hunger01 > 0.09f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.11f);
  REQUIRE(animals.find(ent(2))->hunger01 > 0.29f);
  REQUIRE(animals.find(ent(2))->hunger01 < 0.31f);

  // Не-скот: false, пастбище и голод не меняются.
  REQUIRE_FALSE(animals.graze(ent(3), 1.0f));
  REQUIRE(animals.find(ent(3))->pasture01 == 0.0f);
  REQUIRE(animals.find(ent(3))->hunger01 == 0.5f);
  REQUIRE_FALSE(animals.graze(ent(4), 1.0f));
  REQUIRE(animals.find(ent(4))->pasture01 == 0.0f);
  REQUIRE(animals.find(ent(4))->hunger01 == 0.5f);
  REQUIRE_FALSE(animals.graze(ent(5), 1.0f));
  REQUIRE(animals.find(ent(5))->pasture01 == 0.0f);
  REQUIRE_FALSE(animals.graze(ent(6), 1.0f));
  REQUIRE(animals.find(ent(6))->pasture01 == 0.0f);

  // Нет животного — false.
  REQUIRE_FALSE(animals.graze(ent(99), 1.0f));

  // Ноль/отрицательное/NaN сбрасывают пастбище в 0, но вызов остаётся успешным.
  REQUIRE(animals.graze(ent(2), 0.0f));
  REQUIRE(animals.find(ent(2))->pasture01 == 0.0f);
  REQUIRE(animals.graze(ent(1), -1.0f));
  REQUIRE(animals.find(ent(1))->pasture01 == 0.0f);
  REQUIRE(animals.graze(ent(1), std::numeric_limits<float>::quiet_NaN()));
  REQUIRE(animals.find(ent(1))->pasture01 == 0.0f);

  // Без пастбища голод в этих настройках (hunger_per_day == 0) не растёт.
  animals.tick_day(1.0f);
  REQUIRE(animals.find(ent(1))->hunger01 > 0.09f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.11f);
  REQUIRE(animals.find(ent(2))->hunger01 > 0.29f);
  REQUIRE(animals.find(ent(2))->hunger01 < 0.31f);

  // Ниже нуля голод не уходит: 0.05 - 0.2 = 0.
  nd::Animal starving = make_animal(7, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  starving.hunger01 = 0.05f;
  REQUIRE(animals.add(starving));
  REQUIRE(animals.graze(ent(7), 1.0f));
  animals.tick_day(1.0f);
  REQUIRE(animals.find(ent(7))->hunger01 == 0.0f);

  // graze_all — то же назначение пастбища одним проходом, только для скота.
  nd::AnimalSystem herd(params);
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
  REQUIRE(herd.find(ent(1))->pasture01 == 1.0f);
  REQUIRE(herd.find(ent(2))->pasture01 == 1.0f);
  REQUIRE(herd.find(ent(3))->pasture01 == 0.0f);
  REQUIRE(herd.find(ent(1))->hunger01 == 0.5f); // голод ещё не тронут
  herd.tick_day(1.0f);
  REQUIRE(herd.find(ent(1))->hunger01 > 0.29f);
  REQUIRE(herd.find(ent(1))->hunger01 < 0.31f);
  REQUIRE(herd.find(ent(2))->hunger01 > 0.29f);
  REQUIRE(herd.find(ent(2))->hunger01 < 0.31f);
  REQUIRE(herd.find(ent(3))->hunger01 == 0.5f);

  // graze_all(0) снимает пастбище у всего скота (счётчик — сколько обошли).
  REQUIRE(herd.graze_all(0.0f) == 2);
  REQUIRE(herd.find(ent(1))->pasture01 == 0.0f);
  REQUIRE(herd.find(ent(2))->pasture01 == 0.0f);
  herd.tick_day(1.0f);
  REQUIRE(herd.find(ent(1))->hunger01 > 0.29f);
  REQUIRE(herd.find(ent(1))->hunger01 < 0.31f);
}

TEST_CASE("sim_animals: graze_hunger_per_day is at least hunger_per_day", "[sim_animals]") {
  // M44-ANIMALS-06: полное пастбище не может быть слабее дневного голода.
  constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

  nd::AnimalParams low;
  low.hunger_per_day = 0.5f;
  low.graze_hunger_per_day = 0.1f; // слабее голода — поднимается до него
  nd::AnimalSystem low_system(low);
  REQUIRE(low_system.params().graze_hunger_per_day == low_system.params().hunger_per_day);

  nd::AnimalParams negative;
  negative.hunger_per_day = 0.2f;
  negative.graze_hunger_per_day = -5.0f; // отрицательное → 0 → поднимается
  nd::AnimalSystem negative_system(negative);
  REQUIRE(negative_system.params().graze_hunger_per_day == negative_system.params().hunger_per_day);

  nd::AnimalParams nan;
  nan.hunger_per_day = 0.3f;
  nan.graze_hunger_per_day = kNaN;
  nd::AnimalSystem nan_system(nan);
  REQUIRE(nan_system.params().graze_hunger_per_day == nan_system.params().hunger_per_day);

  // Дефолты тоже согласованы: полное пастбище покрывает дневной голод.
  nd::AnimalSystem defaults;
  REQUIRE(defaults.params().graze_hunger_per_day >= defaults.params().hunger_per_day);
  REQUIRE(defaults.params().graze_hunger_per_day > 0.0f);

  // set_params санитизирует так же: выше дневного голода значение сохраняется,
  // ниже — поднимается.
  nd::AnimalParams grown;
  grown.hunger_per_day = 0.9f;
  grown.graze_hunger_per_day = 0.6f;
  defaults.set_params(grown);
  REQUIRE(defaults.params().graze_hunger_per_day == 0.9f);

  nd::AnimalParams no_hunger;
  no_hunger.hunger_per_day = 0.0f;
  no_hunger.graze_hunger_per_day = 0.0f;
  defaults.set_params(no_hunger);
  REQUIRE(defaults.params().graze_hunger_per_day == 0.0f);
}

TEST_CASE("sim_animals: pen bounds are inclusive and gate pasture assignment", "[sim_animals]") {
  // M44-ANIMALS-06: загон ограничивает установку пастбища.
  const nd::AnimalPen pen{nd::Vec3i{0, 0, 0}, nd::Vec3i{4, 4, 1}};
  REQUIRE_FALSE(pen.empty());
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
  REQUIRE_FALSE(single.empty());
  REQUIRE(single.contains(nd::Vec3i{7, 7, 7}));
  REQUIRE_FALSE(single.contains(nd::Vec3i{8, 7, 7}));

  // Перевёрнутые границы не нормализуются: загон пуст и никого не принимает.
  const nd::AnimalPen inverted{nd::Vec3i{5, 0, 0}, nd::Vec3i{0, 0, 0}};
  REQUIRE(inverted.empty());
  REQUIRE_FALSE(inverted.contains(nd::Vec3i{2, 0, 0}));
  REQUIRE_FALSE(nd::in_pen(nd::Vec3i{2, 0, 0}, inverted));

  nd::AnimalParams params;
  params.hunger_per_day = 0.0f;
  params.graze_hunger_per_day = 0.2f;
  nd::AnimalSystem animals(params);
  nd::Animal inside = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock, 2, 2, 1);
  inside.hunger01 = 0.6f;
  nd::Animal outside = make_animal(2, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock, 9, 2, 1);
  outside.hunger01 = 0.6f;
  // Не-скот внутри границ тоже не получает пастбища.
  nd::Animal dog_inside = make_guard(3, 1, 1, 1);
  dog_inside.hunger01 = 0.6f;
  REQUIRE(animals.add(inside));
  REQUIRE(animals.add(outside));
  REQUIRE(animals.add(dog_inside));

  REQUIRE(animals.graze(ent(1), 1.0f, pen));
  REQUIRE(animals.find(ent(1))->pasture01 == 1.0f);
  REQUIRE(animals.find(ent(1))->hunger01 == 0.6f); // голод тронет только tick_day

  REQUIRE_FALSE(animals.graze(ent(2), 1.0f, pen));
  REQUIRE(animals.find(ent(2))->pasture01 == 0.0f);
  REQUIRE(animals.find(ent(2))->hunger01 == 0.6f);

  REQUIRE_FALSE(animals.graze(ent(3), 1.0f, pen)); // собака — не скот
  REQUIRE(animals.find(ent(3))->pasture01 == 0.0f);

  animals.tick_day(1.0f);
  REQUIRE(animals.find(ent(1))->hunger01 > 0.39f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.41f);
  REQUIRE(animals.find(ent(2))->hunger01 == 0.6f);

  // graze_all с загоном назначает пастбище только животному внутри границ.
  REQUIRE(animals.graze_all(0.5f, pen) == 1);
  REQUIRE(animals.find(ent(1))->pasture01 == 0.5f);
  REQUIRE(animals.find(ent(2))->pasture01 == 0.0f);
  animals.tick_day(1.0f);
  REQUIRE(animals.find(ent(1))->hunger01 > 0.29f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.31f);
  REQUIRE(animals.find(ent(2))->hunger01 == 0.6f);

  // Пустой (перевёрнутый) загон не назначает пастбище никому и отзывает уже
  // назначенное (rev M44-ANIMALS-06-review).
  REQUIRE(animals.graze_all(1.0f, inverted) == 0);
  REQUIRE(animals.find(ent(1))->pasture01 == 0.0f);
  REQUIRE(animals.graze(ent(1), 0.5f, pen));
  REQUIRE(animals.find(ent(1))->pasture01 == 0.5f);
  REQUIRE_FALSE(animals.graze(ent(1), 1.0f, inverted));
  REQUIRE(animals.find(ent(1))->pasture01 == 0.0f);

  // Нет животного — false независимо от загона.
  REQUIRE_FALSE(animals.graze(ent(99), 1.0f, pen));

  // rev: скот с pasture01=1, вынесенный из загона, теряет пастбище при
  // отказе загона и tick_day больше его не кормит.
  nd::AnimalSystem revoked(params); // hunger_per_day == 0, graze 0.2
  nd::Animal leaver = make_animal(10, nd::AnimalKind::Goat, nd::AnimalRole::Livestock, 2, 2, 0);
  leaver.hunger01 = 0.5f;
  REQUIRE(revoked.add(leaver));
  REQUIRE(revoked.graze(ent(10), 1.0f, pen));
  REQUIRE(revoked.find(ent(10))->pasture01 == 1.0f);
  nd::Animal* moved = revoked.find(ent(10));
  REQUIRE(moved != nullptr);
  moved->pos = nd::Vec3i{9, 9, 0}; // вышла/вынесена за границы загона
  REQUIRE_FALSE(revoked.graze(ent(10), 1.0f, pen));
  REQUIRE(revoked.find(ent(10))->pasture01 == 0.0f);
  revoked.tick_day(1.0f);
  REQUIRE(revoked.find(ent(10))->hunger01 == 0.5f); // не поела

  // graze_all с загоном тоже отзывает пастбище у вышедшего скота, не считая
  // его в возвращаемом числе.
  REQUIRE(revoked.find(ent(10)) != nullptr);
  REQUIRE(revoked.find(ent(10))->pasture01 == 0.0f);
  // Дадим пастбище точечно без загона, затем вызовем graze_all с загоном:
  // животное вне загона теряет pasture01.
  REQUIRE(revoked.graze(ent(10), 1.0f));
  REQUIRE(revoked.find(ent(10))->pasture01 == 1.0f);
  REQUIRE(revoked.graze_all(0.8f, pen) == 0);
  REQUIRE(revoked.find(ent(10))->pasture01 == 0.0f);
  revoked.tick_day(1.0f);
  REQUIRE(revoked.find(ent(10))->hunger01 == 0.5f);
}

TEST_CASE("sim_animals: full pasture sustains livestock for 30 days without feed",
          "[sim_animals]") {
  // M44-ANIMALS-06, инвариант выживания: полное пастбище >= дневного голода,
  // поэтому скот жив, а без пастбища (или на половине) гибнет.
  // M47-ANIMALS-01: без кормления (fed_today == false) продукции нет даже на
  // полном пастбище.
  nd::AnimalParams params; // дефолты: hunger_per_day 0.5, graze_hunger_per_day 0.6
  REQUIRE(params.graze_hunger_per_day >= params.hunger_per_day);

  nd::AnimalSystem animals(params);
  nd::Animal goat = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  goat.tame = true;
  REQUIRE(animals.add(goat));
  REQUIRE(animals.graze(ent(1), 1.0f)); // пастбище назначается один раз

  std::uint32_t milk = 0;
  for (int day = 0; day < 30; ++day) {
    milk += animals.tick_day(1.0f).milk;
  }
  REQUIRE(animals.size() == 1);
  const nd::Animal* fed = animals.find(ent(1));
  REQUIRE(fed != nullptr);
  REQUIRE(fed->health01 == 1.0f);
  REQUIRE(fed->hunger01 == 0.0f);
  REQUIRE(milk == 0); // без кормления продукции 0

  // Один длинный тик: скот жив, но без кормления молока нет.
  nd::AnimalSystem long_tick(params);
  nd::Animal long_goat = make_animal(2, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  long_goat.tame = true;
  REQUIRE(long_tick.add(long_goat));
  REQUIRE(long_tick.graze(ent(2), 1.0f));
  const nd::AnimalDayResult month = long_tick.tick_day(30.0f);
  REQUIRE(month.milk == 0);
  REQUIRE(long_tick.size() == 1);

  // Без пастбища тот же скот голодает и гибнет.
  nd::AnimalSystem starved(params);
  REQUIRE(starved.add(make_animal(3, nd::AnimalKind::Goat, nd::AnimalRole::Livestock)));
  for (int day = 0; day < 30; ++day) {
    starved.tick_day(1.0f);
  }
  REQUIRE(starved.empty());

  // Половины пастбища не хватает: 0.5 * 0.6 = 0.3 < 0.5 голода в день.
  nd::AnimalSystem half(params);
  REQUIRE(half.add(make_animal(4, nd::AnimalKind::Goat, nd::AnimalRole::Livestock)));
  REQUIRE(half.graze(ent(4), 0.5f));
  for (int day = 0; day < 30; ++day) {
    half.tick_day(1.0f);
  }
  REQUIRE(half.empty());

  // Курица на полном пастбище тоже живёт месяц, но без кормления яиц не даёт.
  nd::AnimalSystem hens(params);
  nd::Animal hen = make_animal(5, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock);
  hen.tame = true;
  REQUIRE(hens.add(hen));
  REQUIRE(hens.graze(ent(5), 1.0f));
  std::uint32_t eggs = 0;
  for (int day = 0; day < 30; ++day) {
    eggs += hens.tick_day(1.0f).eggs;
  }
  REQUIRE(hens.size() == 1);
  REQUIRE(hens.find(ent(5))->health01 == 1.0f);
  REQUIRE(hens.find(ent(5))->hunger01 == 0.0f);
  REQUIRE(eggs == 0);

  nd::AnimalSystem starved_hens(params);
  REQUIRE(starved_hens.add(make_animal(6, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock)));
  for (int day = 0; day < 30; ++day) {
    starved_hens.tick_day(1.0f);
  }
  REQUIRE(starved_hens.empty());
}

TEST_CASE("sim_animals: fed_today requires taming, coverage and condition for production",
          "[sim_animals]") {
  nd::AnimalParams params;
  params.hunger_per_day = 0.0f;
  params.feed_tameness_gain = 0.0f; // не приручаем кормлением
  params.tame_threshold = 1.0f;
  params.feed_hunger_reduction = 0.5f;

  // Дикая (не tame) коза: feed выставляет fed_today, но продукции нет.
  nd::AnimalSystem wild_system(params);
  REQUIRE(wild_system.add(make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock)));
  REQUIRE(wild_system.feed(ent(1), 1.0f));
  REQUIRE(wild_system.find(ent(1))->fed_today);
  REQUIRE_FALSE(wild_system.find(ent(1))->tame);
  REQUIRE(wild_system.tick_day(1.0f) == nd::AnimalDayResult{});
  REQUIRE_FALSE(wild_system.find(ent(1))->fed_today);

  // Приручённая, но непокрытая пастухами коза: кормление есть, продукции нет.
  nd::AnimalSystem uncovered_system(params);
  nd::Animal uncovered = make_animal(2, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  uncovered.tame = true;
  REQUIRE(uncovered_system.add(uncovered));
  REQUIRE(uncovered_system.coverage(0) == 0);
  REQUIRE_FALSE(uncovered_system.find(ent(2))->covered);
  REQUIRE(uncovered_system.feed(ent(2), 1.0f));
  REQUIRE(uncovered_system.find(ent(2))->fed_today);
  REQUIRE(uncovered_system.tick_day(1.0f) == nd::AnimalDayResult{});
  REQUIRE_FALSE(uncovered_system.find(ent(2))->fed_today);

  // Покрытая приручённая коза: 1 корм -> 1 молоко, на следующий день без
  // кормления — снова 0.
  nd::AnimalSystem covered_system(params);
  nd::Animal covered_goat = make_animal(3, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  covered_goat.tame = true;
  REQUIRE(covered_system.add(covered_goat));
  REQUIRE(covered_system.coverage(1) == 1);
  REQUIRE(covered_system.find(ent(3))->covered);
  REQUIRE_FALSE(covered_system.find(ent(3))->fed_today);
  REQUIRE(covered_system.feed(ent(3), 1.0f));
  REQUIRE(covered_system.find(ent(3))->fed_today);
  REQUIRE(covered_system.tick_day(1.0f).milk == 1);
  REQUIRE_FALSE(covered_system.find(ent(3))->fed_today);
  REQUIRE(covered_system.tick_day(1.0f) == nd::AnimalDayResult{});
}

TEST_CASE("sim_animals: herd_feed_units_per_day matches the spec", "[sim_animals]") {
  nd::AnimalParams params;
  params.hunger_per_day = 0.25f;
  params.graze_hunger_per_day = 0.25f; // D-001: не ниже hunger_per_day
  params.feed_hunger_reduction = 0.5f;
  REQUIRE(params.graze_hunger_per_day == 0.25f);

  // 4 покрытых скота на выпасе 0.8 + 2 собаки:
  // ceil(4 * (0.25 - 0.25*0.8)/0.5 + 2 * 0.25/0.5) = ceil(0.4 + 1.0) == 2.
  nd::AnimalSystem covered(params);
  for (std::uint32_t i = 0; i < 4; ++i) {
    REQUIRE(covered.add(make_animal(10 + i, nd::AnimalKind::Goat, nd::AnimalRole::Livestock)));
  }
  REQUIRE(covered.add(make_guard(50)));
  REQUIRE(covered.add(make_guard(51)));
  REQUIRE(covered.coverage(1) == 4); // собак в livestock не считает
  REQUIRE_FALSE(covered.find(ent(50))->covered);
  REQUIRE_FALSE(covered.find(ent(51))->covered);
  for (std::uint32_t i = 0; i < 4; ++i) {
    REQUIRE(covered.graze(ent(10 + i), 0.8f));
  }
  REQUIRE_FALSE(covered.graze(ent(50), 0.8f));
  REQUIRE(covered.herd_feed_units_per_day() == 2u);

  // 4 непокрытых: ceil(4 * 0.25/0.5) == ceil(2.0) == 2, выпас отзывается.
  nd::AnimalSystem uncovered(params);
  for (std::uint32_t i = 0; i < 4; ++i) {
    REQUIRE(uncovered.add(make_animal(20 + i, nd::AnimalKind::Goat, nd::AnimalRole::Livestock)));
  }
  REQUIRE(uncovered.coverage(0) == 0);
  REQUIRE(uncovered.graze_all(0.8f) == 0);
  REQUIRE(uncovered.herd_feed_units_per_day() == 2u);

  // Пустое стадо — 0.
  nd::AnimalSystem empty(params);
  REQUIRE(empty.herd_feed_units_per_day() == 0u);

  // NaN/отрицательные/нулевые доли -> 0.
  nd::AnimalParams negative_hunger = params;
  negative_hunger.hunger_per_day = -1.0f;
  nd::AnimalSystem negative_system(negative_hunger);
  REQUIRE(negative_system.add(make_animal(30, nd::AnimalKind::Goat, nd::AnimalRole::Livestock)));
  REQUIRE(negative_system.herd_feed_units_per_day() == 0u);

  nd::AnimalParams nan_hunger = params;
  nan_hunger.hunger_per_day = std::numeric_limits<float>::quiet_NaN();
  nd::AnimalSystem nan_system(nan_hunger);
  REQUIRE(nan_system.add(make_animal(31, nd::AnimalKind::Goat, nd::AnimalRole::Livestock)));
  REQUIRE(nan_system.herd_feed_units_per_day() == 0u);

  nd::AnimalParams zero_reduction = params;
  zero_reduction.feed_hunger_reduction = 0.0f;
  nd::AnimalSystem zero_system(zero_reduction);
  REQUIRE(zero_system.add(make_animal(32, nd::AnimalKind::Goat, nd::AnimalRole::Livestock)));
  REQUIRE(zero_system.herd_feed_units_per_day() == 0u);

  nd::AnimalParams nan_reduction = params;
  nan_reduction.feed_hunger_reduction = std::numeric_limits<float>::quiet_NaN();
  nd::AnimalSystem nan_reduction_system(nan_reduction);
  REQUIRE(
      nan_reduction_system.add(make_animal(33, nd::AnimalKind::Goat, nd::AnimalRole::Livestock)));
  REQUIRE(nan_reduction_system.herd_feed_units_per_day() == 0u);
}

TEST_CASE("sim_animals: graze(0.8) gives net +0.05 hunger per day at D-001 rates",
          "[sim_animals]") {
  nd::AnimalParams params;
  params.hunger_per_day = 0.25f;
  params.graze_hunger_per_day = 0.1f; // санитизация D-001 -> 0.25
  nd::AnimalSystem animals(params);
  REQUIRE(animals.params().graze_hunger_per_day == 0.25f);

  nd::Animal goat = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  REQUIRE(animals.add(goat));
  REQUIRE(animals.graze(ent(1), 0.8f));
  REQUIRE(animals.find(ent(1))->pasture01 == 0.8f);
  REQUIRE(animals.find(ent(1))->hunger01 == 0.0f);
  animals.tick_day(1.0f);
  REQUIRE(animals.find(ent(1))->hunger01 > 0.049f);
  REQUIRE(animals.find(ent(1))->hunger01 < 0.051f);

  // Собака/волк/не-скот не пасутся.
  REQUIRE(animals.add(make_guard(2)));
  REQUIRE(animals.add(make_animal(3, nd::AnimalKind::Wolf, nd::AnimalRole::Wild)));
  REQUIRE(animals.add(make_animal(4, nd::AnimalKind::Dog, nd::AnimalRole::Livestock)));
  REQUIRE_FALSE(animals.graze(ent(2), 0.8f));
  REQUIRE_FALSE(animals.graze(ent(3), 0.8f));
  REQUIRE_FALSE(animals.graze(ent(4), 0.8f));
  REQUIRE(animals.find(ent(2))->pasture01 == 0.0f);
  REQUIRE(animals.find(ent(3))->pasture01 == 0.0f);
  REQUIRE(animals.find(ent(4))->pasture01 == 0.0f);

  // AnimalPen вне границ обнуляет pasture01 (D-001): после отзыва голод
  // растёт на полные 0.25, а не на 0.05.
  nd::AnimalSystem penned(params);
  nd::Animal lifer = make_animal(10, nd::AnimalKind::Goat, nd::AnimalRole::Livestock, 2, 2, 0);
  REQUIRE(penned.add(lifer));
  const nd::AnimalPen pen{nd::Vec3i{0, 0, 0}, nd::Vec3i{4, 4, 1}};
  REQUIRE(penned.graze(ent(10), 0.8f));
  REQUIRE(penned.find(ent(10))->pasture01 == 0.8f);
  penned.find(ent(10))->pos = nd::Vec3i{9, 9, 0};
  REQUIRE_FALSE(penned.graze(ent(10), 0.8f, pen));
  REQUIRE(penned.find(ent(10))->pasture01 == 0.0f);
  penned.tick_day(1.0f);
  REQUIRE(penned.find(ent(10))->hunger01 > 0.249f);
  REQUIRE(penned.find(ent(10))->hunger01 < 0.251f);
}

TEST_CASE("sim_animals: herder coverage marks deterministic first livestock and gates actions",
          "[sim_animals]") {
  nd::AnimalParams params;
  params.hunger_per_day = 0.0f;
  params.graze_hunger_per_day = 0.0f;
  params.breed_cooldown_days = 0.0f;
  params.breed_hunger_max = 1.0f;
  params.feed_hunger_reduction = 0.5f;
  nd::AnimalSystem animals(params);

  // Сырые id добавлены вразнобой; собаки с меньшими id не входят в livestock.
  const std::uint32_t goat_ids[4] = {30, 10, 50, 20};
  for (std::uint32_t id : goat_ids) {
    nd::Animal goat = make_animal(id, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
    goat.tame = true;
    REQUIRE(animals.add(goat));
  }
  REQUIRE(animals.add(make_guard(5)));
  REQUIRE(animals.add(make_guard(6)));

  // herders=1, 2 головы на пастуха -> покрыты первые по сырому id: 10 и 20.
  REQUIRE(animals.coverage(1, 2) == 2);
  REQUIRE(animals.find(ent(10))->covered);
  REQUIRE(animals.find(ent(20))->covered);
  REQUIRE_FALSE(animals.find(ent(30))->covered);
  REQUIRE_FALSE(animals.find(ent(50))->covered);
  REQUIRE_FALSE(animals.find(ent(5))->covered);
  REQUIRE_FALSE(animals.find(ent(6))->covered);

  // Непокрытый скот не пасётся; покрытый — пасётся.
  REQUIRE(animals.graze_all(0.8f) == 2);
  REQUIRE(animals.find(ent(10))->pasture01 == 0.8f);
  REQUIRE(animals.find(ent(20))->pasture01 == 0.8f);
  REQUIRE(animals.find(ent(30))->pasture01 == 0.0f);
  REQUIRE(animals.find(ent(50))->pasture01 == 0.0f);
  REQUIRE_FALSE(animals.graze(ent(30), 0.8f));
  REQUIRE(animals.find(ent(30))->pasture01 == 0.0f);

  // Непокрытый скот не размножается; покрытый — размножается.
  REQUIRE_FALSE(animals.breed(ent(30), ent(50), ent(90)));
  REQUIRE(animals.breed(ent(10), ent(20), ent(91)));
  REQUIRE_FALSE(animals.find(ent(91))->covered); // новорождённый до coverage()

  // Пересчёт покрытия вниз отзывает пастбище у вышедших из покрытия.
  REQUIRE(animals.coverage(0) == 0);
  REQUIRE(animals.find(ent(10))->pasture01 == 0.0f);
  REQUIRE(animals.find(ent(20))->pasture01 == 0.0f);
  REQUIRE_FALSE(animals.find(ent(10))->covered);

  // 2 пастуха по 8 голов покрывают весь скот (4 исходных + потомок 91 = 5),
  // собаки остаются непокрыты.
  REQUIRE(animals.coverage(2) == 5);
  REQUIRE(animals.find(ent(91))->covered);
  REQUIRE_FALSE(animals.find(ent(5))->covered);
  REQUIRE_FALSE(animals.find(ent(6))->covered);
}

TEST_CASE("sim_animals: uncovered livestock does not produce milk or eggs", "[sim_animals]") {
  nd::AnimalParams params;
  params.hunger_per_day = 0.0f;
  params.feed_hunger_reduction = 0.5f;
  nd::AnimalSystem animals(params);

  nd::Animal uncovered_goat = make_animal(1, nd::AnimalKind::Goat, nd::AnimalRole::Livestock);
  uncovered_goat.tame = true;
  nd::Animal uncovered_hen = make_animal(2, nd::AnimalKind::Chicken, nd::AnimalRole::Livestock);
  uncovered_hen.tame = true;
  REQUIRE(animals.add(uncovered_goat));
  REQUIRE(animals.add(uncovered_hen));
  REQUIRE(animals.coverage(0) == 0);
  REQUIRE(animals.feed(ent(1), 1.0f));
  REQUIRE(animals.feed(ent(2), 1.0f));
  REQUIRE(animals.tick_day(1.0f) == nd::AnimalDayResult{});

  // Покрытые тем же кормом дают по 1 продукту.
  REQUIRE(animals.coverage(1) == 2);
  REQUIRE(animals.feed(ent(1), 1.0f));
  REQUIRE(animals.feed(ent(2), 1.0f));
  const nd::AnimalDayResult day = animals.tick_day(1.0f);
  REQUIRE(day.milk == 1);
  REQUIRE(day.eggs == 1);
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

  // M44-ANIMALS-06: выпас применяется в tick_day, поэтому полное пастбище
  // тоже входит в бюджет дня.
  REQUIRE(animals.graze_all(1.0f) == kAnimals);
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

TEST_CASE("sim_animals: 1000 animals graze_all under 2 ms", "[sim_animals][perf]") {
  // M44-ANIMALS-06: назначение пастбища всему стаду одним проходом
  // укладывается в бюджет.
  constexpr std::uint32_t kAnimals = 1000;
  constexpr std::uint32_t kPasses = 50;
  constexpr double kBudgetMsPerPass = 2.0;

  nd::AnimalSystem animals;
  for (std::uint32_t i = 0; i < kAnimals; ++i) {
    REQUIRE(animals.add(make_animal(2000 + i, nd::AnimalKind::Goat, nd::AnimalRole::Livestock,
                                    static_cast<int>(i % 32), static_cast<int>((i / 32) % 32), 0)));
  }

  REQUIRE(animals.graze_all(0.5f) == kAnimals); // прогрев

  const auto start = std::chrono::steady_clock::now();
  for (std::uint32_t pass = 0; pass < kPasses; ++pass) {
    animals.graze_all(1.0f);
  }
  const double elapsed_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  const double per_pass_ms = elapsed_ms / static_cast<double>(kPasses);

  REQUIRE(animals.size() == kAnimals);
  REQUIRE(animals.animals().front().pasture01 == 1.0f);
  std::printf("sim_animals perf: %.3f ms/pass graze_all (%u animals)\n", per_pass_ms,
              static_cast<unsigned>(kAnimals));
  REQUIRE(per_pass_ms < kBudgetMsPerPass);
}
