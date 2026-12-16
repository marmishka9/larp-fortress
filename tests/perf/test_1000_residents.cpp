// tests/perf/test_1000_residents.cpp — перф-сценарий M32-PERF-02.
//
// Зона: tests/perf/** (AGENTS.md §2). Чужой код не правится; используются
// только публичные API модулей:
//   * src/sim/needs/needs.hpp        — NeedsSystem::tick();
//   * src/sim/mood/mood.hpp          — MoodSystem::tick();
//   * src/sim/skills/skills.hpp      — SkillSystem::practice();
//   * src/sim/relations/relationship_graph.hpp — RelationshipGraph::add(),
//     record_memory(), decay(), tick_decay();
//   * src/entities/body/health_system.hpp     — HealthSystem::tick();
//   * src/entities/medical/medical_system.hpp — MedicalSystem::tick();
//   * src/sim/family/family.hpp      — FamilySystem::tick_day().
//
// Сценарий (docs/PERFORMANCE.md §2, §6 — сцена `bench_1000` в части жителей):
//   1000 жителей × 1000 тиков 20 Гц. У КАЖДОГО жителя СВОЁ тело (8 частей,
//   2 жизненно важные, 2 слоя ткани) и свой Health с 4 ранами: одного общего
//   Body больше нет, иначе сценарий врал бы о кеш-локальности и стоимости
//   death_cause() по 1000 телам. Тело копируется один раз в векторе жителей
//   при создании, в тике не копируется и не аллоцируется.
//   На каждом тике — потребности, эмоции, тело/раны, медицина
//   (advance_blood_loss=false: кровь списывает body-система, medical только
//   лечит) и практика навыка.
//   Соцслой: RelationshipGraph с 4 исходящими связями на жителя (мнения
//   +60/+30/-30/-60 с флагами friend/rival/grudge и одно воспоминание весом
//   100). Старение отношений — раз в игровой день (1200 тиков), а не каждый
//   тик: decay(1) + tick_decay() покрывают M30-REL-02, но не раздувают бюджет.
//   ECS не используется: сценарий держит чистые контрактные структуры в одном
//   векторе, поэтому замер меряет стоимость систем, а не реестра.
//
// Методика (как в tests/entities/medical/test_medical_perf.cpp):
//   * прогрев 20 тиков вне замера;
//   * три НЕЗАВИСИМЫХ прогона по 1000 тиков; в REQUIRE идёт лучший (min) p95,
//     потому что одиночный прогон под параллельной сборкой ловит чужую
//     нагрузку CI, а не регрессию;
//   * CPU-время процесса (std::clock), а не wall clock: параллельный ctest
//     иначе приписывает системы ожиданию планировщика ОС;
//   * печатаются фактические p50/p95 каждого прогона.
//
// Память: после третьего прогона owned-ёмкости (capacity векторов частей тела,
// ран/состояний, сам вектор жителей, relationship graph и
// FamilySystem::memory_bytes()) должны совпадать с ёмкостями после первого
// прогона. Горячий путь не должен ни расти, ни аллоцировать: части тела и раны
// лежат в векторах с заранее выделенной ёмкостью, ThoughtBuffer — std::array,
// граф отношений строится один раз до прогрева.
//
// Бюджет задачи: p95 тика <= 5 мс в Debug (M32-PERF-02, acceptance). Для
// Release бюджет жёстче, для ASan — мягче: санитайзер замедляет в несколько раз,
// и сравнивать его с Debug-числом было бы нечестно.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"
#include "contracts/sim.hpp"
#include "family.hpp"
#include "health_system.hpp"
#include "medical_system.hpp"
#include "mood.hpp"
#include "needs.hpp"
#include "relationship_graph.hpp"
#include "skills.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr std::size_t kResidents = 1000;
constexpr std::size_t kTicks = 1000;
constexpr std::size_t kRuns = 3;
constexpr int kWarmupTicks = 20;
constexpr std::size_t kWoundsPerBody = 4;
constexpr std::size_t kBodyParts = 8;
constexpr std::size_t kRelationsPerResident = 4;

constexpr std::size_t kCouples = 1000;
constexpr std::size_t kChildren = 1000;
constexpr std::uint32_t kChildIdBase = 10000;
constexpr int kFamilyDays = 3;

// Один базовый тик 20 Гц: 24 игровых часа за 1200 тиков
// (contracts/core.hpp: kBaseTickHz, src/sim/needs/needs.hpp: kGameHoursPerDay).
constexpr float kDt = 1.0f / static_cast<float>(nd::kBaseTickHz);
constexpr float kGameHoursPerTick = nd::kGameHoursPerDay / 1200.0f;
constexpr float kGameDaysPerTick = 1.0f / 1200.0f;

// Старение отношений — раз в игровой день, а не на каждом тике: 20 Гц * 60 с
// = 1200 тиков. Мнение за день остывает на 1 (decay) и ещё на 1 (tick_decay),
// поэтому связь живёт недели, а не исчезает за прогон.
constexpr std::uint32_t kTicksPerDay = 1200;
constexpr int kOpinionDecayPerDay = 1;
constexpr std::uint32_t kForgetAfterTicks = 2 * kTicksPerDay;
constexpr int kRelationOpinions[kRelationsPerResident] = {60, 30, -30, -60};
constexpr std::uint8_t kRelationFlags[kRelationsPerResident] = {
    nd::relation_flags::kFriend, nd::relation_flags::kFriend, nd::relation_flags::kRival,
    static_cast<std::uint8_t>(nd::relation_flags::kRival | nd::relation_flags::kGrudge)};
constexpr int kRelationMemoryWeight = nd::kMaxMemoryWeight;

// Житель без ECS: ровно те контрактные/модульные структуры, которые тикают.
// Body — значение, а не общий на всех: каждый житель владеет своими частями.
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

nd::BodyPart perf_part(nd::BodyPartId id, nd::BodyPartId parent, float size,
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

// Тело на 8 частей с двумя жизненно важными: скан смерти короткий, модель
// остаётся правдоподобной (как в tests/entities/medical/test_medical_perf.cpp).
nd::Body make_body() {
  nd::Body body;
  body.plan = 1;
  body.parts.reserve(kBodyParts);
  body.parts.push_back(perf_part(1, 0, 0.45f, bit(nd::BodyFunction::Circulation), true));
  body.parts.push_back(
      perf_part(2, 1, 0.08f, bit(nd::BodyFunction::Sight) | bit(nd::BodyFunction::Speech), true));
  body.parts.push_back(perf_part(3, 1, 0.07f, bit(nd::BodyFunction::Movement), false));
  body.parts.push_back(perf_part(4, 1, 0.07f, bit(nd::BodyFunction::Movement), false));
  body.parts.push_back(perf_part(5, 1, 0.12f, bit(nd::BodyFunction::Standing), false));
  body.parts.push_back(perf_part(6, 1, 0.12f, bit(nd::BodyFunction::Standing), false));
  body.parts.push_back(perf_part(7, 1, 0.05f, 0, false));
  body.parts.push_back(perf_part(8, 7, 0.05f, 0, false));
  return body;
}

// 4 раны на тело: не смертельные и медленно кровоточащие, чтобы тело
// оставалось живым весь прогон и горячий путь не вырождался в early-out.
nd::Wound perf_wound(int index) {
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

std::vector<Resident> make_residents() {
  std::vector<Resident> residents(kResidents);
  for (Resident& resident : residents) {
    resident.needs = {};
    resident.mood = {};
    resident.personality = {};
    // Тело кладётся в вектор жителей ровно при создании: в векторе у каждого
    // своя ёмкость parts, в тике копирования/аллокаций нет.
    resident.body = make_body();
    resident.health.wounds.reserve(kWoundsPerBody);
    for (std::size_t i = 0; i < kWoundsPerBody; ++i) {
      resident.health.wounds.push_back(perf_wound(static_cast<int>(i)));
    }
  }
  return residents;
}

nd::EntityId ent(std::uint32_t raw) {
  return static_cast<nd::EntityId>(raw);
}

// ~4 связи на жителя: три дружеских/нейтральных и одна резко отрицательная,
// плюс одно воспоминание. Строится ДО прогрева, поэтому rehash и рост
// хеш-таблицы не попадают в замер. false — граф не принял ребро.
bool setup_relations(nd::RelationshipGraph& relations) {
  for (std::size_t i = 0; i < kResidents; ++i) {
    const nd::EntityId a = ent(static_cast<std::uint32_t>(i + 1));
    nd::EntityId first_target = nd::kNoEntity;
    for (std::size_t k = 0; k < kRelationsPerResident; ++k) {
      const std::size_t target = (i + 1 + k * 7) % kResidents;
      const nd::EntityId b = ent(static_cast<std::uint32_t>(target + 1));
      if (!relations.add(a, b, kRelationOpinions[k], kRelationFlags[k])) {
        return false;
      }
      if (k == 0) {
        first_target = b;
      }
    }
    if (!relations.record_memory(a, first_target, nd::SocialEvent::Help, 0,
                                 kRelationMemoryWeight)) {
      return false;
    }
  }
  return true;
}

// Один тик всех 1000 жителей. Системы безсостоятельные и передаются снаружи
// (в планировщике они жили бы в SystemDesc); состояние жителя — параметр.
// Старение отношений выполняется раз в игровой день: дневной decay() тянет
// мнение к 0, tick_decay() гасит память и снимает устаревшие флаги.
void simulate_tick(std::vector<Resident>& residents, nd::RelationshipGraph& relations,
                   const nd::NeedsSystem& needs_system, const nd::MoodSystem& mood_system,
                   const nd::body::HealthSystem& health_system,
                   const nd::medical::MedicalSystem& medical_system, nd::Tick now,
                   std::uint32_t& relation_days) {
  if (now != 0 && now % kTicksPerDay == 0) {
    relations.decay(kOpinionDecayPerDay);
    nd::tick_decay(relations, now, kForgetAfterTicks);
    ++relation_days;
  }
  for (std::size_t i = 0; i < residents.size(); ++i) {
    Resident& resident = residents[i];
    needs_system.tick(resident.needs, kGameHoursPerTick);
    mood_system.tick(resident.mood, resident.thoughts, resident.needs, resident.personality, now,
                     kGameDaysPerTick);
    // Своё тело жителя владеет кровью; medical при дефолтных параметрах её
    // не списывает.
    health_system.tick(resident.body, resident.health, kDt);
    medical_system.tick(resident.body, resident.health, kDt);
    resident.skills.practice((i % 2 == 0) ? nd::Skill::Mining : nd::Skill::Cooking, 1.0f, 1.0f);
  }
}

// Owned-память жителей: capacity, а не size — именно ёмкости выдают
// рост/утечку. Сами структуры живут inline (ThoughtBuffer/SkillSystem), поэтому
// в счёт идут вектор жителей, части каждого тела и векторы Health.
std::size_t resident_bytes(const std::vector<Resident>& residents) {
  std::size_t total = residents.capacity() * sizeof(Resident);
  for (const Resident& resident : residents) {
    total += resident.body.parts.capacity() * sizeof(nd::BodyPart);
    total += resident.health.wounds.capacity() * sizeof(nd::Wound);
    total += resident.health.conditions.capacity() * sizeof(nd::Condition);
  }
  return total;
}

std::size_t body_bytes(const std::vector<Resident>& residents) {
  std::size_t total = 0;
  for (const Resident& resident : residents) {
    total += resident.body.parts.capacity() * sizeof(nd::BodyPart);
  }
  return total;
}

// Тело каждого жителя должно быть полным и своим: 8 частей, не меньше двух
// жизненно важных, своя ёмкость (не разделённая с соседом).
std::size_t malformed_bodies(const std::vector<Resident>& residents) {
  std::size_t bad = 0;
  for (std::size_t i = 0; i < residents.size(); ++i) {
    const nd::Body& body = residents[i].body;
    std::size_t vital = 0;
    for (const nd::BodyPart& part : body.parts) {
      if (part.vital) {
        ++vital;
      }
    }
    if (body.parts.size() != kBodyParts || vital != 2) {
      ++bad;
    }
    if (i > 0 && residents[i - 1].body.parts.data() == body.parts.data()) {
      ++bad; // общее тело на двоих — ровно то, что задача убирает
    }
  }
  return bad;
}

std::size_t misallocated_wound_vectors(const std::vector<Resident>& residents) {
  std::size_t bad = 0;
  for (const Resident& resident : residents) {
    if (resident.health.wounds.capacity() != kWoundsPerBody) {
      ++bad;
    }
  }
  return bad;
}

} // namespace

TEST_CASE("perf_1000: 1000 residents x 1000 ticks p95 within budget", "[perf][perf_1000]") {
  std::vector<Resident> residents = make_residents();

  nd::RelationshipGraph relations;
  REQUIRE(setup_relations(relations));
  const std::size_t relations_bytes = relations.memory_bytes();
  const int opinion_initial = relations.opinion(ent(1), ent(2));
  REQUIRE(opinion_initial == kRelationOpinions[0]);

  const nd::NeedsSystem needs_system;
  const nd::MoodSystem mood_system;
  const nd::body::HealthSystem health_system;
  // advance_blood_loss = false по умолчанию: кровь ведёт body, medical лечит.
  const nd::medical::MedicalSystem medical_system;

  std::uint32_t relation_days = 0;

  // Прогрев вне замера: страницы, кеш, предсказатели веток.
  for (int tick = 0; tick < kWarmupTicks; ++tick) {
    simulate_tick(residents, relations, needs_system, mood_system, health_system, medical_system,
                  static_cast<nd::Tick>(tick), relation_days);
  }

  // Один буфер замеров на все прогоны: измерение не должно само аллоцировать.
  std::array<double, kTicks> samples{};
  std::array<double, kRuns> run_p50{};
  std::array<double, kRuns> run_p95{};
  std::size_t bytes_first_run = 0;

  nd::Tick now = static_cast<nd::Tick>(kWarmupTicks);
  for (std::size_t run = 0; run < kRuns; ++run) {
    for (std::size_t tick = 0; tick < kTicks; ++tick) {
      // CPU-время процесса, а не wall clock (см. шапку файла).
      const std::clock_t cpu_start = std::clock();
      simulate_tick(residents, relations, needs_system, mood_system, health_system, medical_system,
                    now, relation_days);
      const std::clock_t cpu_finish = std::clock();
      samples[tick] = 1000.0 * static_cast<double>(cpu_finish - cpu_start) /
                      static_cast<double>(CLOCKS_PER_SEC);
      ++now;
    }

    std::sort(samples.begin(), samples.end());
    run_p50[run] = samples[kTicks / 2];
    run_p95[run] = samples[kTicks * 95 / 100];

    if (run == 0) {
      bytes_first_run = resident_bytes(residents);
    }
  }

  const double best_p95_ms = *std::min_element(run_p95.begin(), run_p95.end());

  std::printf("perf_1000: 1000 residents x 1000 ticks (cpu), p50 runs = %.3f / %.3f / %.3f ms, "
              "p95 runs = %.3f / %.3f / %.3f ms, best p95 = %.3f ms\n",
              run_p50[0], run_p50[1], run_p50[2], run_p95[0], run_p95[1], run_p95[2], best_p95_ms);
  std::printf("perf_1000: owned bytes first/last = %zu / %zu (bodies %zu B, %.1f KiB; "
              "sizeof(Resident) = %zu, sizeof(BodyPart) = %zu, sizeof(Wound) = %zu)\n",
              bytes_first_run, resident_bytes(residents), body_bytes(residents),
              static_cast<double>(body_bytes(residents)) / 1024.0, sizeof(Resident),
              sizeof(nd::BodyPart), sizeof(nd::Wound));
  std::printf("perf_1000 relations: edges = %zu, memories = %zu, owned bytes = %zu, "
              "day decays = %u, opinion(1->2) = %d\n",
              relations.edge_count(), relations.memory_entries(), relations.memory_bytes(),
              relation_days, relations.opinion(ent(1), ent(2)));

  // --- состояние наблюдаемо (иначе цикл можно выкинуть) --------------------
  REQUIRE(residents[0].health.wounds.size() == kWoundsPerBody);
  REQUIRE(residents[0].body.parts.size() == kBodyParts);
  REQUIRE(residents[1].body.parts.data() != residents[0].body.parts.data());
  REQUIRE(residents[0].health.blood > 0.9f); // тела живы, кровь не слита
  REQUIRE(residents[0].skills.level(nd::Skill::Mining) > 0);
  REQUIRE(residents[1].skills.level(nd::Skill::Cooking) > 0);
  REQUIRE(residents[0].thoughts.empty()); // мыслей не добавляли — память inline

  // --- тысяча тел, не одно общее ------------------------------------------
  REQUIRE(malformed_bodies(residents) == 0);

  // --- соцслой: связи есть, старение идёт раз в день, память на месте -----
  REQUIRE(relations.edge_count() == kResidents * kRelationsPerResident);
  REQUIRE(relations.memory_entries() == kResidents);
  REQUIRE(relations.degree(ent(1)) == kRelationsPerResident);
  // relation_days >= 2 при 3 прогонах по 1000 тиков (границы дней 1200/2400).
  REQUIRE(relation_days >= 2);
  REQUIRE(relations.opinion(ent(1), ent(2)) ==
          opinion_initial -
              static_cast<int>(relation_days) * (kOpinionDecayPerDay + nd::kTickOpinionDecay));
  // Дружба (56) держит флаг, вражда (-56) — обиду: decay не «съедает» связи.
  REQUIRE(nd::has_relation_flag(relations.flags(ent(1), ent(2)), nd::relation_flags::kFriend));
  REQUIRE(relations.memory_bytes() == relations_bytes);

  // --- нет роста памяти между прогонами -----------------------------------
  REQUIRE(misallocated_wound_vectors(residents) == 0);
  REQUIRE(resident_bytes(residents) == bytes_first_run);

  // --- бюджет -------------------------------------------------------------
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMs = 30.0;
#elif defined(NDEBUG)
  constexpr double kBudgetMs = 2.0;
#else
  constexpr double kBudgetMs = 5.0;
#endif
  std::printf("perf_1000: budget = %.1f ms/tick\n", kBudgetMs);
  REQUIRE(best_p95_ms < kBudgetMs);
}

TEST_CASE("perf_1000: 1000 couples + 1000 children tick_day within budget",
          "[perf][perf_1000][family]") {
  nd::FamilySystem family;
  for (std::size_t i = 0; i < kCouples; ++i) {
    const auto a = static_cast<std::uint32_t>(2 * i + 1);
    const auto b = static_cast<std::uint32_t>(2 * i + 2);
    REQUIRE(family.add_marriage(ent(a), ent(b), 0));
  }
  for (std::size_t i = 0; i < kChildren; ++i) {
    const auto a = static_cast<std::uint32_t>(2 * i + 1);
    const auto b = static_cast<std::uint32_t>(2 * i + 2);
    const auto child = static_cast<std::uint32_t>(kChildIdBase + i);
    REQUIRE(family.add_child(ent(child), ent(a), ent(b), 0) != nullptr);
  }

  nd::Rng rng{2024};
  // Прогрев дня: векторы уже с ёмкостью, первый вызов всё равно дороже.
  family.tick_day(rng, {}, 0);
  const std::size_t bytes_before = family.memory_bytes();

  std::array<double, kFamilyDays> day_ms{};
  for (int day = 1; day <= kFamilyDays; ++day) {
    const std::clock_t cpu_start = std::clock();
    const nd::FamilyDayResult result = family.tick_day(rng, {}, static_cast<nd::Tick>(day));
    const std::clock_t cpu_finish = std::clock();
    day_ms[static_cast<std::size_t>(day - 1)] =
        1000.0 * static_cast<double>(cpu_finish - cpu_start) / static_cast<double>(CLOCKS_PER_SEC);
    // Без spawner родов нет, поэтому счётчик births всегда 0.
    REQUIRE(result.births == 0);
  }

  const double best_day_ms = *std::min_element(day_ms.begin(), day_ms.end());
  std::printf("perf_1000 family: days = %.3f / %.3f / %.3f ms, best = %.3f ms "
              "(%zu couples + %zu children)\n",
              day_ms[0], day_ms[1], day_ms[2], best_day_ms, kCouples, kChildren);
  std::printf("perf_1000 family: memory bytes %zu -> %zu\n", bytes_before, family.memory_bytes());

  REQUIRE(family.married_count() == kCouples);
  REQUIRE(family.child_count() == kChildren);
  // Прогрев + kFamilyDays игровых дней: дети постарели ровно на столько.
  REQUIRE(family.find_child(ent(static_cast<std::uint32_t>(kChildIdBase)))->age_days ==
          static_cast<std::uint32_t>(kFamilyDays + 1));
  // Без events и spawner новые записи не появляются — память не растёт.
  REQUIRE(family.memory_bytes() == bytes_before);

  // Бюджет family.hpp: tick_day() для 1000 пар + 1000 детей < 1 мс Debug.
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMsPerDay = 8.0;
#else
  constexpr double kBudgetMsPerDay = 1.0;
#endif
  std::printf("perf_1000 family: budget = %.1f ms/day\n", kBudgetMsPerDay);
  REQUIRE(best_day_ms < kBudgetMsPerDay);
}
