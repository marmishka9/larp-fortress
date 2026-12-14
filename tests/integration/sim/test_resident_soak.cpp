// tests/integration/sim/test_resident_soak.cpp — soak-прогон стека жителя (M46-TEST-01).
//
// Зона: tests/integration/sim/** (tester, AGENTS.md §2). Чужой код не правится,
// используются только публичные API модулей:
//   * src/sim/needs/needs.hpp        — NeedsSystem::tick();
//   * src/sim/mood/mood.hpp          — MoodSystem::tick();
//   * src/sim/skills/skills.hpp      — SkillSystem::practice()/xp()/level();
//   * src/sim/relations/relationship_graph.hpp — add(), record_memory(),
//     decay(), tick_decay(), opinion(), flags();
//   * src/sim/family/family.hpp      — add_marriage(), tick_day();
//   * src/entities/body/health_system.hpp — HealthSystem::tick()/death_cause().
//
// Зачем отдельный soak, если есть tests/perf/test_1000_residents.cpp:
// перф-сцена меряет бюджет на коротком окне (1000 тиков) и проверяет, что
// память не растёт между прогонами. Здесь проверяется то, чего перф-тест не
// видит по построению: ЧТО происходит с состоянием за несколько игровых дней
// непрерывной симуляции и не появилось ли скрытого общего состояния.
//
// Инварианты (реальные, не тавтологии):
//   1) потребности не растут: NeedSystem только уменьшает значения, пока никто
//      не кормит и не поит; проверяется на границе каждого игрового дня;
//   2) кровь не растёт: HealthSystem списывает её на кровотечение и не
//      восстанавливает; тела живы весь прогон (death_cause == None);
//   3) mood/stress в контрактных границах -100..100 / 0..100, все float-виталы
//      конечны (NaN в горячем пути — это баг, а не «шум»);
//   4) навыки монотонны и не выше kMaxSkillLevel: practice() не отнимает опыт;
//   5) отношения живут: число рёбер и воспоминаний постоянно, |мнение| не
//      растёт (дневное старение), флаги не теряются за 4 дня;
//   6) семья: браки не распадаются, дней в браке ровно столько, сколько
//      tick_day(); без spawner детей нет; память семьи не растёт;
//   7) owned-память (ёмкости тел/ран/графа/семьи) после 4 дней равна памяти
//      после первого дня — горячий путь не аллоцирует;
//   8) два экземпляра симуляции, тикающие по очереди, дают тот же checksum, что
//      и последовательный прогон: у модулей нет скрытого общего состояния.
//
// Флейк-факторы исключены: нет реального времени, сети, потоков и случайности
// кроме детерминированного family Rng; нет проверок бюджета (их место —
// tests/perf). Проверки идут по счётчикам нарушений, а не по одному CHECK на
// жителя, чтобы вывод оставался читаемым.

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"
#include "contracts/sim.hpp"

#include "family.hpp"
#include "health_system.hpp"
#include "mood.hpp"
#include "needs.hpp"
#include "relationship_graph.hpp"
#include "rng.hpp"
#include "skills.hpp"
#include "time.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr std::size_t kBodyParts = 8;
constexpr std::size_t kWoundsPerBody = 4;
constexpr std::size_t kRelationsPerResident = 4;

// Один игровой день = 1200 тиков при 20 Гц (contracts/core.hpp, time.hpp).
constexpr std::uint32_t kTicksPerDay = 1200;
constexpr std::uint32_t kForgetAfterTicks = 2 * kTicksPerDay;

constexpr float kDt = 1.0f / static_cast<float>(nd::kBaseTickHz);
constexpr float kGameHoursPerTick = nd::kGameHoursPerDay / static_cast<float>(kTicksPerDay);
constexpr float kGameDaysPerTick = 1.0f / static_cast<float>(kTicksPerDay);

// Те же исходные мнения/флаги, что в перф-сцене: две дружбы, соперник и
// обида. Пороги relation_tier (+25/-25/-50) не пересекаются за 4 дня decay.
constexpr int kRelationOpinions[kRelationsPerResident] = {60, 30, -30, -60};
constexpr std::uint8_t kRelationFlags[kRelationsPerResident] = {
    nd::relation_flags::kFriend, nd::relation_flags::kFriend, nd::relation_flags::kRival,
    static_cast<std::uint8_t>(nd::relation_flags::kRival | nd::relation_flags::kGrudge)};

constexpr std::uint64_t kFnvOffset = 1469598103934665603ULL;

std::uint64_t mix(std::uint64_t hash, std::uint64_t value) {
  hash ^= value + 0x9E3779B97F4A7C15ULL + (hash << 6u) + (hash >> 2u);
  return hash;
}

// Побитовое смешивание float: детерминированно между прогонами в одном
// процессе и между запусками бинарника (в отличие от сравнения через double).
std::uint64_t mix_float(std::uint64_t hash, float value) {
  std::uint32_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  return mix(hash, bits);
}

// Житель без ECS: ровно те контрактные структуры, которые тикают.
struct Resident {
  nd::Needs needs;
  nd::Mood mood;
  nd::ThoughtBuffer thoughts;
  nd::Personality personality;
  nd::SkillSystem skills;
  nd::Body body;
  nd::Health health;
};

std::uint32_t bit(nd::BodyFunction function) noexcept {
  return static_cast<std::uint32_t>(function);
}

nd::BodyPart soak_part(nd::BodyPartId id, nd::BodyPartId parent, float size,
                       std::uint32_t functions, bool vital) {
  nd::BodyPart part;
  part.id = id;
  part.parent = parent;
  part.size = size;
  part.functions = functions;
  part.vital = vital;
  part.tissue_count = 2;
  part.tissues[0].thickness_m = 0.002f;
  part.tissues[1].thickness_m = 0.02f;
  part.tissues[0].integrity = 1.0f;
  part.tissues[1].integrity = 1.0f;
  return part;
}

nd::Body make_body() {
  nd::Body body;
  body.plan = 1;
  body.parts.reserve(kBodyParts);
  body.parts.push_back(soak_part(1, 0, 0.45f, bit(nd::BodyFunction::Circulation), true));
  body.parts.push_back(
      soak_part(2, 1, 0.08f, bit(nd::BodyFunction::Sight) | bit(nd::BodyFunction::Speech), true));
  body.parts.push_back(soak_part(3, 1, 0.07f, bit(nd::BodyFunction::Movement), false));
  body.parts.push_back(soak_part(4, 1, 0.07f, bit(nd::BodyFunction::Movement), false));
  body.parts.push_back(soak_part(5, 1, 0.12f, bit(nd::BodyFunction::Standing), false));
  body.parts.push_back(soak_part(6, 1, 0.12f, bit(nd::BodyFunction::Standing), false));
  body.parts.push_back(soak_part(7, 1, 0.05f, 0, false));
  body.parts.push_back(soak_part(8, 7, 0.05f, 0, false));
  return body;
}

// Несмертельные, медленно кровоточащие раны: кровь чуть убывает, но тела
// остаются живы весь soak, поэтому инвариант «кровь не растёт» наблюдаем.
nd::Wound soak_wound(int index) {
  nd::Wound wound;
  wound.type = (index % 2 == 0) ? nd::WoundType::Cut : nd::WoundType::Blunt;
  wound.part = static_cast<nd::BodyPartId>(1 + index % 8);
  wound.depth = 0.01f;
  wound.size = 0.005f;
  wound.bleeding = 0.0001f + 0.00005f * static_cast<float>(index);
  wound.infection = 0.05f;
  wound.pain = 0.3f;
  wound.created_tick = 1;
  wound.tissue_layer = 0;
  wound.nerve_damage = 0.1f;
  return wound;
}

nd::EntityId ent(std::uint32_t raw) {
  return static_cast<nd::EntityId>(raw);
}

std::vector<Resident> make_residents(std::size_t count) {
  std::vector<Resident> residents(count);
  for (Resident& resident : residents) {
    resident.body = make_body();
    resident.health.wounds.reserve(kWoundsPerBody);
    for (std::size_t i = 0; i < kWoundsPerBody; ++i) {
      resident.health.wounds.push_back(soak_wound(static_cast<int>(i)));
    }
  }
  return residents;
}

// NeedSystem только уменьшает значения; компактная проверка без 8 CHECK на
// жителя. Сравнение по контрактным байтам, а не по float-шкале.
bool needs_not_increased(const nd::Needs& before, const nd::Needs& after) {
  return after.hunger <= before.hunger && after.thirst <= before.thirst &&
         after.sleep <= before.sleep && after.comfort <= before.comfort &&
         after.hygiene <= before.hygiene && after.social <= before.social &&
         after.fun <= before.fun && after.safety <= before.safety;
}

int magnitude(int value) {
  return value < 0 ? -value : value;
}

struct DaySample {
  double mean_hunger = 0.0;
  double mean_blood = 0.0;
  std::int16_t min_mood = 0;
  std::int16_t max_mood = 0;
  std::int16_t max_stress = 0;
  std::uint64_t skill_xp_sum = 0;
  int opinion_1_2 = 0;
  std::size_t violations = 0;
};

// Один мир симуляции: жители, соцграф, семья и часы. Никакого глобального
// состояния — два экземпляра не влияют друг на друга (проверяется ниже).
struct Colony {
  Colony(std::uint64_t seed, std::size_t resident_count)
      : residents(make_residents(resident_count)), family_rng(nd::seed_from_u64(seed)) {
    setup_ok = setup_relations() && setup_family();
  }

  std::vector<Resident> residents;
  nd::RelationshipGraph relations;
  nd::FamilySystem family;
  nd::Rng family_rng;
  nd::NeedsSystem needs_system;
  nd::MoodSystem mood_system;
  nd::body::HealthSystem health_system;
  nd::Clock clock{};
  std::uint32_t days_ticked = 0;
  bool setup_ok = false;

  bool setup_relations() {
    for (std::size_t i = 0; i < residents.size(); ++i) {
      const nd::EntityId a = ent(static_cast<std::uint32_t>(i + 1));
      nd::EntityId first_target = nd::kNoEntity;
      for (std::size_t k = 0; k < kRelationsPerResident; ++k) {
        const std::size_t target = (i + 1 + k * 7) % residents.size();
        const nd::EntityId b = ent(static_cast<std::uint32_t>(target + 1));
        if (!relations.add(a, b, kRelationOpinions[k], kRelationFlags[k])) {
          return false;
        }
        if (k == 0) {
          first_target = b;
        }
      }
      if (!relations.record_memory(a, first_target, nd::SocialEvent::Help, 0,
                                   nd::kMaxMemoryWeight)) {
        return false;
      }
    }
    return true;
  }

  bool setup_family() {
    const std::size_t couples = residents.size() / 2;
    for (std::size_t i = 0; i < couples; ++i) {
      const auto a = static_cast<std::uint32_t>(2 * i + 1);
      const auto b = static_cast<std::uint32_t>(2 * i + 2);
      if (!family.add_marriage(ent(a), ent(b), 0)) {
        return false;
      }
    }
    return true;
  }

  // Один базовый тик 20 Гц. Игровой день закрывается на тиках 1200/2400/...:
  // отношения стареют раз в день, семья проживает день, часы идут вперёд.
  void tick_once() {
    nd::advance(clock, 1);
    const nd::Tick now = clock.tick;

    for (std::size_t i = 0; i < residents.size(); ++i) {
      Resident& resident = residents[i];
      needs_system.tick(resident.needs, kGameHoursPerTick);
      mood_system.tick(resident.mood, resident.thoughts, resident.needs, resident.personality, now,
                       kGameDaysPerTick);
      (void)health_system.tick(resident.body, resident.health, kDt);
      resident.skills.practice((i % 2 == 0) ? nd::Skill::Mining : nd::Skill::Cooking, 1.0f, 1.0f);
    }

    if (now % kTicksPerDay == 0) {
      // Дневное и тиковое старение: мнение/память остывают, флаги снимаются
      // только при выходе за порог, рёбра и воспоминания остаются.
      relations.decay(1, 1);
      nd::tick_decay(relations, now, kForgetAfterTicks);
      // Без spawner родов нет: беременности могут начинаться, но детей и
      // событий в этом окне не появляется.
      family.tick_day(family_rng, {}, now);
      ++days_ticked;
    }
  }

  // Owned-память: ёмкости, а не size — именно они выдают рост в горячем пути.
  std::size_t owned_bytes() const {
    std::size_t total = residents.capacity() * sizeof(Resident);
    for (const Resident& resident : residents) {
      total += resident.body.parts.capacity() * sizeof(nd::BodyPart);
      total += resident.health.wounds.capacity() * sizeof(nd::Wound);
      total += resident.health.conditions.capacity() * sizeof(nd::Condition);
    }
    total += relations.memory_bytes();
    total += family.memory_bytes();
    return total;
  }

  // Полный checksum состояния: жители, соцграф, семья, часы. Порядок обхода
  // фиксирован (индексы/сырые id), поэтому результат не зависит от адресов.
  std::uint64_t checksum() const {
    std::uint64_t hash = kFnvOffset;
    for (const Resident& resident : residents) {
      hash = mix(hash, resident.needs.hunger);
      hash = mix(hash, resident.needs.thirst);
      hash = mix(hash, resident.needs.sleep);
      hash = mix(hash, resident.needs.comfort);
      hash = mix(hash, resident.needs.hygiene);
      hash = mix(hash, resident.needs.social);
      hash = mix(hash, resident.needs.fun);
      hash = mix(hash, resident.needs.safety);
      hash = mix(hash, static_cast<std::uint16_t>(resident.mood.mood));
      hash = mix(hash, static_cast<std::uint16_t>(resident.mood.stress));
      hash = mix_float(hash, resident.health.blood);
      hash = mix_float(hash, resident.health.pain);
      hash = mix(hash, resident.health.wounds.size());
      for (const nd::Wound& wound : resident.health.wounds) {
        hash = mix(hash, wound.part);
        hash = mix_float(hash, wound.bleeding);
      }
      hash = mix(hash, resident.skills.xp(nd::Skill::Mining));
      hash = mix(hash, resident.skills.xp(nd::Skill::Cooking));
    }

    for (std::size_t i = 0; i < residents.size(); ++i) {
      const nd::EntityId a = ent(static_cast<std::uint32_t>(i + 1));
      for (std::size_t k = 0; k < kRelationsPerResident; ++k) {
        const std::size_t target = (i + 1 + k * 7) % residents.size();
        const nd::EntityId b = ent(static_cast<std::uint32_t>(target + 1));
        hash = mix(hash, static_cast<std::uint16_t>(relations.opinion(a, b) + 100));
        hash = mix(hash, relations.flags(a, b));
      }
    }
    hash = mix(hash, relations.edge_count());
    hash = mix(hash, relations.memory_entries());

    hash = mix(hash, family.married_count());
    hash = mix(hash, family.child_count());
    for (const nd::Marriage& marriage : family.marriages()) {
      hash = mix(hash, static_cast<std::uint32_t>(marriage.a));
      hash = mix(hash, static_cast<std::uint32_t>(marriage.b));
      hash = mix(hash, marriage.days_married);
      hash = mix(hash, marriage.pregnancy_days);
      hash = mix(hash, static_cast<std::uint32_t>(marriage.expectant));
    }
    hash = mix(hash, family.memory_bytes());

    hash = mix(hash, clock.tick);
    hash = mix(hash, clock.tick_in_day);
    hash = mix(hash, clock.day);
    hash = mix(hash, clock.month);
    hash = mix(hash, clock.year);
    hash = mix(hash, days_ticked);
    return hash;
  }
};

// Снимок одного дня: агрегаты для печати и счётчик нарушений инвариантов.
DaySample sample_day(Colony& colony, std::vector<nd::Needs>& previous_needs,
                     std::vector<float>& previous_blood, std::uint64_t& previous_skill_xp) {
  DaySample sample;
  sample.min_mood = 0;
  sample.max_mood = 0;
  std::int16_t min_mood = 127;
  std::int16_t max_mood = -128;
  std::int16_t max_stress = 0;

  for (std::size_t i = 0; i < colony.residents.size(); ++i) {
    const Resident& resident = colony.residents[i];

    if (!needs_not_increased(previous_needs[i], resident.needs)) {
      ++sample.violations;
    }
    previous_needs[i] = resident.needs;

    if (!(resident.health.blood <= previous_blood[i] + 1e-6f)) {
      ++sample.violations; // кровь не восстанавливается тиком
    }
    previous_blood[i] = resident.health.blood;

    if (!std::isfinite(resident.health.blood) || !std::isfinite(resident.health.pain) ||
        !std::isfinite(resident.health.shock) || !std::isfinite(resident.health.consciousness)) {
      ++sample.violations;
    }

    if (resident.mood.mood < nd::kMoodMin || resident.mood.mood > nd::kMoodMax ||
        resident.mood.stress < nd::kStressMin || resident.mood.stress > nd::kStressMax) {
      ++sample.violations;
    }
    if (resident.mood.mood < min_mood) {
      min_mood = resident.mood.mood;
    }
    if (resident.mood.mood > max_mood) {
      max_mood = resident.mood.mood;
    }
    if (resident.mood.stress > max_stress) {
      max_stress = resident.mood.stress;
    }

    if (resident.skills.level(nd::Skill::Mining) > nd::kMaxSkillLevel ||
        resident.skills.level(nd::Skill::Cooking) > nd::kMaxSkillLevel) {
      ++sample.violations;
    }

    if (resident.health.wounds.size() != kWoundsPerBody) {
      ++sample.violations; // тик не лечит и не плодит раны
    }

    if (colony.health_system.death_cause(resident.body, resident.health) !=
        nd::body::DeathCause::None) {
      ++sample.violations;
    }

    sample.mean_hunger += static_cast<double>(nd::need_value(resident.needs, nd::NeedKind::Hunger));
    sample.mean_blood += static_cast<double>(resident.health.blood);
    sample.skill_xp_sum += resident.skills.xp(nd::Skill::Mining);
    sample.skill_xp_sum += resident.skills.xp(nd::Skill::Cooking);
  }

  const double population = static_cast<double>(colony.residents.size());
  sample.mean_hunger /= population;
  sample.mean_blood /= population;
  sample.min_mood = min_mood;
  sample.max_mood = max_mood;
  sample.max_stress = max_stress;
  sample.opinion_1_2 = colony.relations.opinion(ent(1), ent(2));

  if (sample.skill_xp_sum < previous_skill_xp) {
    ++sample.violations; // practice() не отнимает опыт
  }
  previous_skill_xp = sample.skill_xp_sum;
  return sample;
}

} // namespace

TEST_CASE("sim_integration: 1000 residents soak four game days", "[sim_integration][soak]") {
  constexpr std::size_t kPopulation = 1000;
  constexpr std::uint32_t kDays = 4;

  Colony colony(0x5EED1234ULL, kPopulation);
  REQUIRE(colony.setup_ok);
  REQUIRE(colony.residents.size() == kPopulation);
  REQUIRE(colony.relations.edge_count() == kPopulation * kRelationsPerResident);
  REQUIRE(colony.relations.memory_entries() == kPopulation);
  REQUIRE(colony.family.married_count() == kPopulation / 2);

  std::vector<nd::Needs> previous_needs(kPopulation);
  std::vector<float> previous_blood(kPopulation, 1.0f);
  for (std::size_t i = 0; i < kPopulation; ++i) {
    previous_needs[i] = colony.residents[i].needs;
  }
  std::uint64_t previous_skill_xp = 0;
  int previous_opinion = kRelationOpinions[0];
  std::size_t bytes_after_first_day = 0;

  for (std::uint32_t day = 1; day <= kDays; ++day) {
    for (std::uint32_t tick = 0; tick < kTicksPerDay; ++tick) {
      colony.tick_once();
    }

    const DaySample sample = sample_day(colony, previous_needs, previous_blood, previous_skill_xp);
    std::printf("sim_soak: day=%u hunger_mean=%.2f blood_mean=%.4f mood=[%d..%d] stress_max=%d "
                "skill_xp=%llu opinion(1->2)=%d\n",
                day, sample.mean_hunger, sample.mean_blood, static_cast<int>(sample.min_mood),
                static_cast<int>(sample.max_mood), static_cast<int>(sample.max_stress),
                static_cast<unsigned long long>(sample.skill_xp_sum), sample.opinion_1_2);

    CHECK(sample.violations == 0);

    // Часы: ровно day * 1200 тиков, день календаря сдвинулся на day.
    CHECK(colony.clock.tick == static_cast<nd::Tick>(day) * kTicksPerDay);
    CHECK(colony.clock.tick_in_day == 0u);
    CHECK(colony.clock.day == day + 1);
    CHECK(colony.clock.month == 1u);
    CHECK(colony.days_ticked == day);

    // Соцграф: число рёбер/воспоминаний постоянно, мнение остывает к нулю.
    CHECK(colony.relations.edge_count() == kPopulation * kRelationsPerResident);
    CHECK(colony.relations.memory_entries() == kPopulation);
    CHECK(magnitude(sample.opinion_1_2) <= magnitude(previous_opinion));
    previous_opinion = sample.opinion_1_2;

    // Семья: браки не распадаются, дней ровно day, детей без spawner нет.
    CHECK(colony.family.married_count() == kPopulation / 2);
    CHECK(colony.family.child_count() == 0);
    REQUIRE_FALSE(colony.family.marriages().empty());
    CHECK(colony.family.marriages()[0].days_married == day);

    if (day == 1) {
      bytes_after_first_day = colony.owned_bytes();
    }
  }

  // Горячий путь не аллоцирует: ёмкости после 4 дней равны ёмкостям после 1-го.
  CHECK(colony.owned_bytes() == bytes_after_first_day);

  // Наблюдаемые следы симуляции: жители живы, навыки реально выросли,
  // дружба пережила старение.
  CHECK(colony.residents[0].health.blood > 0.9f);
  CHECK(colony.residents[0].skills.level(nd::Skill::Mining) >= 1);
  CHECK(colony.residents[1].skills.level(nd::Skill::Cooking) >= 1);
  CHECK(colony.residents[0].body.parts.size() == kBodyParts);
  CHECK(colony.relations.has(ent(1), ent(2)));
  CHECK(nd::has_relation_flag(colony.relations.flags(ent(1), ent(2)), nd::relation_flags::kFriend));
}

TEST_CASE("sim_integration: soak is deterministic and isolated between instances",
          "[sim_integration][soak][determinism]") {
  constexpr std::size_t kPopulation = 64;
  constexpr std::uint32_t kTicks = 2 * kTicksPerDay + 137; // два дня и хвост
  constexpr std::uint64_t kSeed = 0xABCDEFULL;

  // Последовательный прогон — эталон.
  Colony sequential(kSeed, kPopulation);
  REQUIRE(sequential.setup_ok);
  for (std::uint32_t tick = 0; tick < kTicks; ++tick) {
    sequential.tick_once();
  }
  const std::uint64_t expected = sequential.checksum();

  // Два экземпляра по очереди: если хоть один модуль держит общее состояние,
  // состояние первого уплывёт от эталона.
  Colony first(kSeed, kPopulation);
  Colony second(kSeed, kPopulation);
  REQUIRE(first.setup_ok);
  REQUIRE(second.setup_ok);
  for (std::uint32_t tick = 0; tick < kTicks; ++tick) {
    first.tick_once();
    second.tick_once();
  }

  CHECK(first.checksum() == expected);
  CHECK(second.checksum() == expected);
  // Повторный checksum стабилен: функция не зависит от порядка вызовов.
  CHECK(sequential.checksum() == expected);

  std::printf("sim_soak: isolation checksum=%016llx ticks=%u population=%zu\n",
              static_cast<unsigned long long>(expected), kTicks, kPopulation);
}
