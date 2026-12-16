// tests/golden/sim/test_golden_sim.cpp — golden-сцена стека жителя (M46-TEST-01).
//
// Зона: tests/golden/sim/** (tester, AGENTS.md §2). Чужой код не правится.
//
// Назначение: зафиксировать ДЕТЕРМИНИЗМ не только ядра, но и симуляционных
// систем, которые реально меняют состояние жителя за игровой день:
// потребности, эмоции, тело/кровь, навыки, отношения и семья. Сцена
// воспроизводит ту же логику дня, что тест soak
// (tests/integration/sim), но в виде отдельного бинарника с CLI — её можно
// запустить дважды из разных процессов и сравнить строку `hash=`: это делает
// tools/scenarios/run_scenario.sh (образец — tests/tools/core/run_core_smoke.sh).
//
// Проверяется:
//   * один сид -> одинаковый checksum состояния И событий, в том числе между
//     двумя прогонами сцены в одном процессе;
//   * разные сиды -> разный checksum;
//   * событие TickBegin доставляется ровно один раз на тик (EventBus ядра не
//     ломается при работе рядом с sim-системами);
//   * 1200 тиков = один игровой день (календарь core: 28 дней, 12 месяцев);
//   * семья и отношения доходят до конца сцены без потери записей: браки не
//     распадаются, число рёбер постоянно, без spawner детей нет;
//   * навык, которым житель занимался, действительно вырос (цикл не выкинут
//     оптимизатором и не «залип» на округлении).
//
// Никакого реального времени, сети и потоков: только детерминированный Rng
// семьи. Коды возврата: 0 — ок, 1 — инвариант нарушен, 2 — флаг пока не
// поддержан, 64 — ошибка аргументов.

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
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

namespace {

constexpr std::uint64_t kDefaultSeed = 0x5EED1234ULL;
constexpr int kDefaultTicks = 2400;
constexpr int kDefaultResidents = 256;
constexpr int kMaxTicks = 100000;
// 9 — минимальный размер, при котором шаблон рёбер (i, i+1, i+8) не даёт
// self-edge и дублей; сцена держит этот инвариант для ЛЮБОГО допустимого
// населения, а не только для значения по умолчанию.
constexpr int kMinResidents = 9;
constexpr int kMaxResidents = 4096;
constexpr int kMaxWorkers = 1024;

constexpr std::uint32_t kTicksPerDay = 1200;
constexpr std::size_t kBodyParts = 4;
constexpr std::size_t kWoundsPerBody = 2;
constexpr std::size_t kRelationsPerResident = 2;
constexpr std::uint32_t kForgetAfterTicks = 2 * kTicksPerDay;

constexpr float kDt = 1.0f / static_cast<float>(nd::kBaseTickHz);
constexpr float kGameHoursPerTick = nd::kGameHoursPerDay / static_cast<float>(kTicksPerDay);
constexpr float kGameDaysPerTick = 1.0f / static_cast<float>(kTicksPerDay);

constexpr int kExitOk = 0;
constexpr int kExitFailed = 1;
constexpr int kExitUnsupported = 2;
constexpr int kExitUsage = 64;

struct Options {
  bool fixed_rng = false;
  int workers = 1;
  std::uint64_t seed = kDefaultSeed;
  int ticks = kDefaultTicks;
  int residents = kDefaultResidents;
};

enum class ParseStatus { Ok, Help, UsageError, Unsupported };

const char* usage_text() {
  return "tests_sim_golden — golden-сцена стека жителя «Глубины»\n"
         "\n"
         "Использование:\n"
         "  tests_sim_golden --workers=1 --fixed-rng [--seed=N] [--ticks=N]\n"
         "                   [--residents=N]\n"
         "\n"
         "Опции:\n"
         "  --workers=N     воркеров сцены; поддержан только 1\n"
         "  --fixed-rng     обязателен: фиксированный сид вместо случайного\n"
         "  --seed=N        сид сцены (по умолчанию 0x5EED1234)\n"
         "  --ticks=N       тиков сцены, 1..100000 (по умолчанию 2400)\n"
         "  --residents=N   жителей сцены, 9..4096 (по умолчанию 256)\n"
         "  -h, --help      эта справка\n"
         "\n"
         "Коды возврата: 0 — ок, 1 — инвариант нарушен, 2 — флаг не "
         "поддержан, 64 — ошибка аргументов.\n";
}

bool parse_u64(std::string_view text, std::uint64_t& out) {
  if (text.empty()) {
    return false;
  }
  const std::string buffer(text);
  errno = 0;
  char* end = nullptr;
  const unsigned long long value = std::strtoull(buffer.c_str(), &end, 10);
  if (errno != 0 || end == buffer.c_str() || *end != '\0') {
    return false;
  }
  out = static_cast<std::uint64_t>(value);
  return true;
}

bool parse_int(std::string_view text, int& out) {
  if (text.empty()) {
    return false;
  }
  const std::string buffer(text);
  errno = 0;
  char* end = nullptr;
  const long long value = std::strtoll(buffer.c_str(), &end, 10);
  if (errno != 0 || end == buffer.c_str() || *end != '\0') {
    return false;
  }
  if (value < -2147483647LL || value > 2147483647LL) {
    return false;
  }
  out = static_cast<int>(value);
  return true;
}

ParseStatus parse_args(int argc, const char* const* argv, Options& options, std::string& error) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg(argv[i]);

    if (arg == "-h" || arg == "--help") {
      return ParseStatus::Help;
    }
    if (arg == "--fixed-rng") {
      options.fixed_rng = true;
      continue;
    }

    std::string_view key = arg;
    std::string_view inline_value;
    bool has_inline = false;
    const std::size_t equal = arg.find('=');
    if (equal != std::string_view::npos) {
      key = arg.substr(0, equal);
      inline_value = arg.substr(equal + 1);
      has_inline = true;
    }

    const auto take_value = [&](std::string_view& out) -> bool {
      if (has_inline) {
        out = inline_value;
        return true;
      }
      if (i + 1 >= argc) {
        error = "опция '" + std::string(key) + "' требует значения";
        return false;
      }
      out = std::string_view(argv[++i]);
      return true;
    };

    std::string_view value;
    if (key == "--workers") {
      if (!take_value(value)) {
        return ParseStatus::UsageError;
      }
      int workers = 0;
      if (!parse_int(value, workers) || workers < 1 || workers > kMaxWorkers) {
        error = "--workers: ожидается 1.." + std::to_string(kMaxWorkers) + ", получено '" +
                std::string(value) + "'";
        return ParseStatus::UsageError;
      }
      options.workers = workers;
    } else if (key == "--seed") {
      if (!take_value(value)) {
        return ParseStatus::UsageError;
      }
      std::uint64_t seed = 0;
      if (!parse_u64(value, seed)) {
        error = "--seed: ожидается беззнаковое целое, получено '" + std::string(value) + "'";
        return ParseStatus::UsageError;
      }
      options.seed = seed;
    } else if (key == "--ticks") {
      if (!take_value(value)) {
        return ParseStatus::UsageError;
      }
      int ticks = 0;
      if (!parse_int(value, ticks) || ticks < 1 || ticks > kMaxTicks) {
        error = "--ticks: ожидается 1.." + std::to_string(kMaxTicks) + ", получено '" +
                std::string(value) + "'";
        return ParseStatus::UsageError;
      }
      options.ticks = ticks;
    } else if (key == "--residents") {
      if (!take_value(value)) {
        return ParseStatus::UsageError;
      }
      int residents = 0;
      if (!parse_int(value, residents) || residents < kMinResidents || residents > kMaxResidents) {
        error = "--residents: ожидается " + std::to_string(kMinResidents) + ".." +
                std::to_string(kMaxResidents) + ", получено '" + std::string(value) + "'";
        return ParseStatus::UsageError;
      }
      options.residents = residents;
    } else {
      error = "неизвестная опция '" + std::string(arg) + "'";
      return ParseStatus::UsageError;
    }
  }

  if (!options.fixed_rng) {
    error = "golden-сценарий требует --fixed-rng (иначе результат не детерминирован)";
    return ParseStatus::UsageError;
  }
  if (options.workers != 1) {
    error = "поддержан только --workers=1; параллельная сцена не детерминирована по аренам";
    return ParseStatus::Unsupported;
  }
  return ParseStatus::Ok;
}

// Свёртка состояния: boost-подобный hash_combine, только целочисленная
// арифметика, поэтому результат не зависит от платформы и адресов памяти.
void mix(std::uint64_t& hash, std::uint64_t value) {
  hash ^= value + 0x9E3779B97F4A7C15ULL + (hash << 6u) + (hash >> 2u);
}

void mix_float(std::uint64_t& hash, float value) {
  std::uint32_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  mix(hash, bits);
}

std::uint32_t bit(nd::BodyFunction function) noexcept {
  return static_cast<std::uint32_t>(function);
}

nd::BodyPart golden_part(nd::BodyPartId id, nd::BodyPartId parent, float size,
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

nd::Body golden_body() {
  nd::Body body;
  body.plan = 1;
  body.parts.reserve(kBodyParts);
  body.parts.push_back(golden_part(1, 0, 0.45f, bit(nd::BodyFunction::Circulation), true));
  body.parts.push_back(golden_part(2, 1, 0.08f, bit(nd::BodyFunction::Sight), false));
  body.parts.push_back(golden_part(3, 1, 0.07f, bit(nd::BodyFunction::Movement), false));
  body.parts.push_back(golden_part(4, 1, 0.07f, bit(nd::BodyFunction::Standing), false));
  return body;
}

nd::Wound golden_wound(int index) {
  nd::Wound wound;
  wound.type = (index % 2 == 0) ? nd::WoundType::Cut : nd::WoundType::Blunt;
  wound.part = static_cast<nd::BodyPartId>(1 + index % 4);
  wound.depth = 0.01f;
  wound.size = 0.004f;
  wound.bleeding = 0.0001f;
  wound.infection = 0.02f;
  wound.pain = 0.2f;
  wound.created_tick = 1;
  wound.tissue_layer = 0;
  wound.nerve_damage = 0.05f;
  return wound;
}

nd::EntityId ent(std::uint32_t raw) {
  return static_cast<nd::EntityId>(raw);
}

struct Resident {
  nd::Needs needs;
  nd::Mood mood;
  nd::ThoughtBuffer thoughts;
  nd::Personality personality;
  nd::SkillSystem skills;
  nd::Body body;
  nd::Health health;
};

// Приёмник TickBegin: считает доставки и свёртку payload-тиков.
struct EventSink {
  std::uint64_t count = 0;
  std::uint64_t hash = 1469598103934665603ULL;
};

void on_tick_begin(void* owner, const void* payload, std::size_t size) {
  auto* sink = static_cast<EventSink*>(owner);
  ++sink->count;
  if (payload == nullptr || size != sizeof(nd::Tick)) {
    return;
  }
  nd::Tick tick = 0;
  std::memcpy(&tick, payload, sizeof(tick));
  mix(sink->hash, tick);
}

struct SceneResult {
  std::uint64_t hash = 0;
  std::uint64_t event_hash = 0;
  std::uint64_t events = 0;
  nd::Tick tick = 0;
  std::uint32_t tick_in_day = 0;
  std::uint32_t day = 0;
  std::uint32_t month = 0;
  std::uint32_t year = 0;
  std::size_t edges = 0;
  std::size_t memories = 0;
  std::size_t marriages = 0;
  std::size_t children = 0;
  std::uint32_t mining_xp = 0;
};

// Детерминированная сцена: симуляция N жителей на T тиков с дневным
// закрытием отношений и семьи.
SceneResult run_scene(std::uint64_t seed, int ticks, int resident_count) {
  const std::size_t population = static_cast<std::size_t>(resident_count);
  std::vector<Resident> residents(population);
  for (std::size_t i = 0; i < residents.size(); ++i) {
    Resident& resident = residents[i];
    resident.body = golden_body();
    resident.health.wounds.reserve(kWoundsPerBody);
    for (std::size_t w = 0; w < kWoundsPerBody; ++w) {
      resident.health.wounds.push_back(golden_wound(static_cast<int>(w)));
    }
    // Личность в golden-сцене синтезируется из сида (как per-entity Rng в
    // core golden): сид обязан влиять на траекторию mood/stress, иначе проверка
    // «разные сиды — разный checksum» была бы тавтологией на пустом месте.
    // Фаза +1 оставляет 0 корневому сиду.
    nd::Rng personality_rng = nd::split_rng(seed, static_cast<std::uint64_t>(i) + 1u);
    for (std::uint8_t& facet : resident.personality.facets) {
      facet = static_cast<std::uint8_t>(personality_rng.range(0, 255));
    }
    for (std::uint8_t& value : resident.personality.values) {
      value = static_cast<std::uint8_t>(personality_rng.range(0, 255));
    }
  }

  nd::RelationshipGraph relations;
  for (std::size_t i = 0; i < population; ++i) {
    const nd::EntityId a = ent(static_cast<std::uint32_t>(i + 1));
    for (std::size_t k = 0; k < kRelationsPerResident; ++k) {
      const std::size_t target = (i + 1 + k * 7) % population;
      const nd::EntityId b = ent(static_cast<std::uint32_t>(target + 1));
      const int opinion = k == 0 ? 60 : -30;
      const std::uint8_t flags = k == 0 ? nd::relation_flags::kFriend : nd::relation_flags::kRival;
      relations.add(a, b, opinion, flags);
    }
    relations.record_memory(a, ent(static_cast<std::uint32_t>((i + 1) % population + 1)),
                            nd::SocialEvent::Help, 0, nd::kMaxMemoryWeight);
  }

  nd::FamilySystem family;
  for (std::size_t i = 0; i < population / 2; ++i) {
    const auto a = static_cast<std::uint32_t>(2 * i + 1);
    const auto b = static_cast<std::uint32_t>(2 * i + 2);
    family.add_marriage(ent(a), ent(b), 0);
  }

  nd::Rng family_rng = nd::seed_from_u64(seed);
  const nd::NeedsSystem needs_system;
  const nd::MoodSystem mood_system;
  const nd::body::HealthSystem health_system;

  nd::EventBus bus;
  EventSink sink;
  bus.subscribe(nd::EventId::TickBegin, &sink, &on_tick_begin);

  nd::Clock clock{};
  std::uint64_t hash = 1469598103934665603ULL;

  for (int t = 0; t < ticks; ++t) {
    nd::advance(clock, 1);
    const nd::Tick now = clock.tick;

    for (std::size_t i = 0; i < population; ++i) {
      Resident& resident = residents[i];
      needs_system.tick(resident.needs, kGameHoursPerTick);
      mood_system.tick(resident.mood, resident.thoughts, resident.needs, resident.personality, now,
                       kGameDaysPerTick);
      (void)health_system.tick(resident.body, resident.health, kDt);
      resident.skills.practice((i % 2 == 0) ? nd::Skill::Mining : nd::Skill::Cooking, 1.0f, 1.0f);
    }

    if (now % kTicksPerDay == 0) {
      relations.decay(1, 1);
      nd::tick_decay(relations, now, kForgetAfterTicks);
      family.tick_day(family_rng, {}, now);
    }

    bus.publish(nd::EventId::TickBegin, clock.tick);
    bus.dispatch();

    // Checksum порядка создания: дескрипторы не входят, порядок фиксирован
    // индексами, поэтому результат не зависит от раскладки контейнеров.
    for (std::size_t i = 0; i < population; ++i) {
      const Resident& resident = residents[i];
      mix(hash, resident.needs.hunger);
      mix(hash, resident.needs.thirst);
      mix(hash, resident.needs.sleep);
      mix(hash, resident.needs.comfort);
      mix(hash, resident.needs.hygiene);
      mix(hash, resident.needs.social);
      mix(hash, resident.needs.fun);
      mix(hash, resident.needs.safety);
      mix(hash, static_cast<std::uint16_t>(resident.mood.mood));
      mix(hash, static_cast<std::uint16_t>(resident.mood.stress));
      mix_float(hash, resident.thoughts.mood_carry);
      mix_float(hash, resident.thoughts.stress_carry);
      mix_float(hash, resident.health.blood);
      mix(hash, resident.skills.xp(nd::Skill::Mining));
      mix(hash, resident.skills.xp(nd::Skill::Cooking));
    }
    for (std::size_t i = 0; i < population; ++i) {
      const nd::EntityId a = ent(static_cast<std::uint32_t>(i + 1));
      for (std::size_t k = 0; k < kRelationsPerResident; ++k) {
        const std::size_t target = (i + 1 + k * 7) % population;
        const nd::EntityId b = ent(static_cast<std::uint32_t>(target + 1));
        mix(hash, static_cast<std::uint16_t>(relations.opinion(a, b) + 100));
      }
    }
    mix(hash, clock.tick);
    mix(hash, clock.tick_in_day);
  }

  // Семейное состояние входит в checksum: беременность и дни брака — тоже
  // состояние мира, и golden обязан ловить их изменение между прогонами.
  mix(hash, family.married_count());
  mix(hash, family.child_count());
  for (const nd::Marriage& marriage : family.marriages()) {
    mix(hash, static_cast<std::uint32_t>(marriage.a));
    mix(hash, static_cast<std::uint32_t>(marriage.b));
    mix(hash, marriage.days_married);
    mix(hash, marriage.pregnancy_days);
    mix(hash, static_cast<std::uint32_t>(marriage.expectant));
  }
  // Ёмкости контейнеров (memory_bytes) намеренно не входят в checksum: это
  // политика роста std::vector, а не состояние мира. Аллокации контролирует
  // owned_bytes в soak-тесте.

  SceneResult result;
  result.hash = hash;
  result.event_hash = sink.hash;
  result.events = sink.count;
  result.tick = clock.tick;
  result.tick_in_day = clock.tick_in_day;
  result.day = clock.day;
  result.month = clock.month;
  result.year = clock.year;
  result.edges = relations.edge_count();
  result.memories = relations.memory_entries();
  result.marriages = family.married_count();
  result.children = family.child_count();
  result.mining_xp = residents.empty() ? 0 : residents[0].skills.xp(nd::Skill::Mining);
  return result;
}

// Самопроверка парсера: не зависит от аргументов процесса, поэтому ctest
// проверяет и happy path, и отказы.
void check_parser(bool& ok) {
  std::string error;
  Options probe;

  const auto expect_status = [&](const char* label, int argc, const char* const* argv,
                                 ParseStatus expected) {
    probe = Options{};
    error.clear();
    const ParseStatus actual = parse_args(argc, argv, probe, error);
    if (actual != expected) {
      std::fprintf(stderr, "sim_golden: FAIL: парсер '%s' вернул не ожидаемый статус\n", label);
      ok = false;
    }
  };

  {
    const char* args[] = {"golden"};
    expect_status("без --fixed-rng", 1, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--workers=2"};
    expect_status("workers=2", 3, args, ParseStatus::Unsupported);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--workers=0"};
    expect_status("workers=0", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--seed=abc"};
    expect_status("seed=abc", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--ticks=0"};
    expect_status("ticks=0", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--residents=0"};
    expect_status("residents=0", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--residents=8"};
    expect_status("residents=8", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--nope"};
    expect_status("неизвестная опция", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "-h"};
    expect_status("-h", 2, args, ParseStatus::Help);
  }

  {
    const char* args[] = {"golden",  "--workers=1", "--fixed-rng", "--seed", "77",
                          "--ticks", "5",           "--residents", "16"};
    probe = Options{};
    error.clear();
    const ParseStatus status = parse_args(9, args, probe, error);
    if (status != ParseStatus::Ok || probe.seed != 77 || probe.ticks != 5 ||
        probe.residents != 16 || probe.workers != 1 || !probe.fixed_rng) {
      std::fprintf(stderr, "sim_golden: FAIL: парсер не провёл значения опций\n");
      ok = false;
    }
  }
}

} // namespace

int main(int argc, char** argv) {
  Options options;
  std::string error;
  const ParseStatus status = parse_args(argc, argv, options, error);

  if (status == ParseStatus::Help) {
    std::printf("%s", usage_text());
    return kExitOk;
  }
  if (status == ParseStatus::UsageError) {
    std::fprintf(stderr, "sim_golden: %s\n\n%s", error.c_str(), usage_text());
    return kExitUsage;
  }
  if (status == ParseStatus::Unsupported) {
    std::fprintf(stderr, "sim_golden: %s\n", error.c_str());
    return kExitUnsupported;
  }

  bool ok = true;
  const auto expect = [&ok](bool condition, const char* message) {
    if (!condition) {
      std::fprintf(stderr, "sim_golden: FAIL: %s\n", message);
      ok = false;
    }
  };

  check_parser(ok);

  // Детерминизм: один сид — один checksum, включая повторный прогон в процессе.
  const SceneResult first = run_scene(options.seed, options.ticks, options.residents);
  const SceneResult second = run_scene(options.seed, options.ticks, options.residents);
  expect(first.hash == second.hash, "одинаковый сид дал разный checksum состояния");
  expect(first.event_hash == second.event_hash, "одинаковый сид дал разный checksum событий");
  expect(first.events == second.events, "одинаковый сид дал разное число событий");

  // Другой сид — другой поток Rng семьи и другой checksum.
  const SceneResult other =
      run_scene(options.seed ^ 0x9E3779B97F4A7C15ULL, options.ticks, options.residents);
  expect(first.hash != other.hash, "разные сиды дали одинаковый checksum");

  // События живут ровно тик: одна доставка TickBegin на тик.
  expect(first.events == static_cast<std::uint64_t>(options.ticks),
         "число доставленных событий != числу тиков");
  expect(first.tick == static_cast<nd::Tick>(options.ticks), "часы не прошли ticks тиков");

  // Соцграф и семья не теряют записей за сцену.
  const std::size_t population = static_cast<std::size_t>(options.residents);
  expect(first.edges == population * kRelationsPerResident, "потеряны рёбра графа отношений");
  expect(first.memories == population, "потеряны воспоминания графа отношений");
  expect(first.marriages == population / 2, "браки не сохранились");
  expect(first.children == 0, "без spawner детей быть не должно");
  expect(first.mining_xp > 0, "навык жителя не вырос за сцену");

  // Календарь: 1200 тиков — ровно один день, day начинается с 1. Население —
  // kMinResidents, чтобы сцена не нарушала собственный инвариант шаблона рёбер.
  const SceneResult one_day = run_scene(options.seed, 1200, kMinResidents);
  expect(one_day.tick == 1200, "1200 тиков не дошли до tick=1200");
  expect(one_day.tick_in_day == 0u, "после 1200 тиков tick_in_day должен быть 0");
  expect(one_day.day == 2u, "после одного дня day должен стать 2");
  expect(one_day.month == 1u, "после одного дня месяц не должен меняться");

  nd::Clock calendar{};
  nd::advance(calendar, nd::ticks_per_year);
  expect(calendar.year == 2u, "через 336 дней год должен стать 2");
  expect(calendar.month == 1u, "через год месяц должен вернуться к 1");
  expect(calendar.day == 1u, "через год день должен вернуться к 1");
  expect(calendar.tick_in_day == 0u, "через год tick_in_day должен быть 0");

  if (!ok) {
    std::fprintf(stderr, "sim_golden: FAILED\n");
    return kExitFailed;
  }

  std::printf("sim_golden: ok workers=%d fixed_rng=%d seed=%llu ticks=%d residents=%d "
              "hash=%016llx events_hash=%016llx events=%llu date=%s\n",
              options.workers, options.fixed_rng ? 1 : 0,
              static_cast<unsigned long long>(options.seed), options.ticks, options.residents,
              static_cast<unsigned long long>(first.hash),
              static_cast<unsigned long long>(first.event_hash),
              static_cast<unsigned long long>(first.events), nd::date_string(calendar).c_str());
  return kExitOk;
}
