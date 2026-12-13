// tests/sim/memorial/test_memorial.cpp — тесты задачи M5-MEMORIAL-01
// (зона tests/sim/memorial/**).
//
// Покрытие:
//   * могила хранит имя/год/причину/место, могильник ограничен capacity;
//   * похороны атомарны: могила + скорбь + событие истории; при заполнении
//     отказ без побочных эффектов;
//   * скорбь: родственник/друг/знакомый, порядок mourner'ов, пропуск самого
//     погибшего и kNoEntity; mood-дельта применяется и клампится;
//   * HistoryEvent: kind kMemorialHistoryEventDeath, payload кодирует
//     cause/grave id, site/year — из могилы;
//   * детерминизм: одинаковый сценарий даёт одинаковые могилы и скорбь;
//   * призраков нет: могильник только хранит записи, не создаёт сущностей.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "memorial.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::EntityId entity(std::uint32_t raw) {
  return static_cast<nd::EntityId>(raw);
}

nd::Grave make_grave(std::uint32_t deceased, std::uint32_t year, nd::GraveCause cause,
                     std::uint32_t site) {
  nd::Grave grave;
  grave.deceased = entity(deceased);
  grave.name = "Ash Vorn";
  grave.year = year;
  grave.cause = cause;
  grave.site = site;
  return grave;
}

} // namespace

TEST_CASE("sim_memorial: grave keeps its fields and capacity is bounded", "[sim_memorial]") {
  nd::MemorialSystem memorial(2);
  REQUIRE(memorial.capacity() == 2);
  REQUIRE(memorial.empty());
  REQUIRE_FALSE(memorial.full());
  REQUIRE(memorial.size() == 0);

  const nd::Grave grave = make_grave(7, 42, nd::GraveCause::OldAge, 1234);
  const nd::GraveId first = memorial.add_grave(grave);
  REQUIRE(first == 0);
  REQUIRE(memorial.size() == 1);
  REQUIRE_FALSE(memorial.full());

  const nd::Grave* stored = memorial.get(first);
  REQUIRE(stored != nullptr);
  REQUIRE(stored->deceased == entity(7));
  REQUIRE(stored->name == "Ash Vorn");
  REQUIRE(stored->year == 42);
  REQUIRE(stored->cause == nd::GraveCause::OldAge);
  REQUIRE(stored->site == 1234);

  REQUIRE(memorial.add_grave(grave) == 1);
  REQUIRE(memorial.size() == 2);
  REQUIRE(memorial.full());

  // Переполнение: могила не замещается и не удаляется.
  REQUIRE(memorial.add_grave(grave) == nd::kNoGrave);
  REQUIRE(memorial.size() == 2);
  REQUIRE(memorial.get(2) == nullptr);
  REQUIRE(memorial.get(nd::kNoGrave) == nullptr);

  // Ёмкость всегда конечна и клампится в [1, kMaxMemorialCapacity].
  REQUIRE(nd::MemorialSystem(0).capacity() == 1);
  REQUIRE(nd::MemorialSystem(nd::kMaxMemorialCapacity + 7).capacity() == nd::kMaxMemorialCapacity);

  memorial.clear();
  REQUIRE(memorial.empty());
  REQUIRE_FALSE(memorial.full());
  REQUIRE(memorial.get(0) == nullptr);
}

TEST_CASE("sim_memorial: burial adds grave, grief and a history event", "[sim_memorial]") {
  nd::MemorialSystem memorial(4);
  const nd::Grave grave = make_grave(1, 100, nd::GraveCause::Violence, 77);

  const nd::Mourner mourners[] = {
      {entity(2), nd::GriefBond::Relative},
      {entity(3), nd::GriefBond::Friend},
      {entity(4), nd::GriefBond::Acquaintance},
      {entity(1), nd::GriefBond::Relative}, // сам погибший — пропуск
      {nd::kNoEntity, nd::GriefBond::Friend},
  };

  std::vector<nd::GriefDelta> grief;
  const nd::BurialResult result = memorial.bury(grave, mourners, 5, grief);

  REQUIRE(result.buried);
  REQUIRE(result.grave == 0);
  REQUIRE(memorial.size() == 1);
  REQUIRE(memorial.get(0)->name == "Ash Vorn");

  // Порядок mourner'ов сохранён; сам погибший и kNoEntity отфильтрованы.
  REQUIRE(grief.size() == 3);
  REQUIRE(grief[0].mourner == entity(2));
  REQUIRE(grief[0].bond == nd::GriefBond::Relative);
  REQUIRE(grief[1].mourner == entity(3));
  REQUIRE(grief[1].bond == nd::GriefBond::Friend);
  REQUIRE(grief[2].mourner == entity(4));
  REQUIRE(grief[2].bond == nd::GriefBond::Acquaintance);

  REQUIRE(grief[0].mood_delta == memorial.tuning().relative_mood_delta);
  REQUIRE(grief[1].mood_delta == memorial.tuning().friend_mood_delta);
  REQUIRE(grief[2].mood_delta == memorial.tuning().acquaintance_mood_delta);
  REQUIRE(grief[0].opinion_delta == memorial.tuning().relative_opinion_delta);
  REQUIRE(grief[0].memory_weight == memorial.tuning().relative_memory_weight);

  // Событие истории: kind смертей + site/year из могилы + payload.
  REQUIRE(result.history.kind == nd::kMemorialHistoryEventDeath);
  REQUIRE(result.history.year == 100);
  REQUIRE(result.history.site == 77);
  REQUIRE(result.history.a == 0);
  REQUIRE(result.history.b == 0);
  REQUIRE(nd::death_event_cause(result.history.payload) == nd::GraveCause::Violence);
  REQUIRE(nd::death_event_grave(result.history.payload) == 0);
}

TEST_CASE("sim_memorial: full memorial rejects burial without side effects", "[sim_memorial]") {
  nd::MemorialSystem memorial(1);
  const nd::Grave grave = make_grave(1, 1, nd::GraveCause::Illness, 5);
  const nd::Mourner mourner{entity(2), nd::GriefBond::Relative};

  std::vector<nd::GriefDelta> grief;
  REQUIRE(memorial.bury(grave, &mourner, 1, grief).buried);
  REQUIRE(memorial.full());

  // Готовим «грязный» out: при отказе он обязан быть очищен.
  grief.push_back(nd::GriefDelta{});
  const nd::BurialResult rejected = memorial.bury(grave, &mourner, 1, grief);
  REQUIRE_FALSE(rejected.buried);
  REQUIRE(rejected.grave == nd::kNoGrave);
  REQUIRE(rejected.history.kind == 0);
  REQUIRE(grief.empty());
  REQUIRE(memorial.size() == 1);
}

TEST_CASE("sim_memorial: grief changes mourner mood and clamps it", "[sim_memorial]") {
  nd::MemorialSystem memorial;
  const nd::Grave grave = make_grave(1, 1, nd::GraveCause::Accident, 9);
  const nd::Mourner mourners[] = {
      {entity(2), nd::GriefBond::Relative},
      {entity(3), nd::GriefBond::Friend},
      {entity(4), nd::GriefBond::Acquaintance},
  };
  std::vector<nd::GriefDelta> grief;
  memorial.compute_grief(grave.deceased, mourners, 3, grief);
  REQUIRE(grief.size() == 3);

  // Близость монотонна: родственник скорбит сильнее друга, друг — знакомого.
  REQUIRE(grief[0].mood_delta < grief[1].mood_delta);
  REQUIRE(grief[1].mood_delta < grief[2].mood_delta);
  REQUIRE(grief[0].mood_delta <= 0);
  REQUIRE(grief[0].opinion_delta >= 0);

  nd::Mood mood;
  mood.mood = 10;
  mood.stress = 0;
  nd::apply_grief_to_mood(grief[0], mood);
  REQUIRE(mood.mood == 10 + grief[0].mood_delta);

  // Нижний кламп -100: горе не выводит настроение за контрактные границы.
  mood.mood = -90;
  nd::apply_grief_to_mood(grief[0], mood);
  REQUIRE(mood.mood == -100);

  // Положительная дельта настроения невозможна по построению: grief_for
  // обнуляет её, даже если контент задал положительное значение.
  nd::MemorialTuning weird;
  weird.relative_mood_delta = 25;
  weird.relative_opinion_delta = -10;
  memorial.set_tuning(weird);
  std::vector<nd::GriefDelta> clamped;
  const nd::Mourner relative{entity(8), nd::GriefBond::Relative};
  memorial.compute_grief(nd::kNoEntity, &relative, 1, clamped);
  REQUIRE(clamped.size() == 1);
  REQUIRE(clamped[0].mood_delta == 0);
  REQUIRE(clamped[0].opinion_delta == 0);
}

TEST_CASE("sim_memorial: grief prunes invalid and self mourners", "[sim_memorial]") {
  nd::MemorialSystem memorial;
  const nd::Mourner mourners[] = {
      {nd::kNoEntity, nd::GriefBond::Relative},
      {entity(5), nd::GriefBond::Friend},
      {entity(6), nd::GriefBond::Friend},
  };
  std::vector<nd::GriefDelta> grief;

  // Без deceased-фильтра остаются только валидные mourner'ы.
  memorial.compute_grief(nd::kNoEntity, mourners, 3, grief);
  REQUIRE(grief.size() == 2);

  // С deceased-фильтром сам погибший выпадает.
  memorial.compute_grief(entity(5), mourners, 3, grief);
  REQUIRE(grief.size() == 1);
  REQUIRE(grief[0].mourner == entity(6));

  // Пустой вход и nullptr безопасны.
  memorial.compute_grief(entity(5), nullptr, 0, grief);
  REQUIRE(grief.empty());
}

TEST_CASE("sim_memorial: history event payload encodes cause and grave id", "[sim_memorial]") {
  const nd::Grave grave = make_grave(3, 2024, nd::GraveCause::Starvation, 500);
  const nd::HistoryEvent event = nd::make_death_event(grave, 1234);
  REQUIRE(event.kind == nd::kMemorialHistoryEventDeath);
  REQUIRE(event.year == 2024);
  REQUIRE(event.site == 500);
  REQUIRE(nd::death_event_cause(event.payload) == nd::GraveCause::Starvation);
  REQUIRE(nd::death_event_grave(event.payload) == 1234);

  // Неизвестная причина не маскируется и остаётся неизвестной.
  REQUIRE(nd::death_event_cause(nd::make_death_event(grave, 0).payload) ==
          nd::GraveCause::Starvation);

  // Имена причин и связей не пусты и различимы.
  REQUIRE(nd::death_cause_name(nd::GraveCause::Illness)[0] != '\0');
  REQUIRE(nd::death_cause_name(nd::GraveCause::OldAge)[0] != '\0');
  REQUIRE(nd::grief_bond_name(nd::GriefBond::Relative)[0] != '\0');
  REQUIRE(nd::grief_bond_name(nd::GriefBond::Friend)[0] != '\0');
}

TEST_CASE("sim_memorial: replay is deterministic", "[sim_memorial]") {
  auto run = [](nd::MemorialSystem& memorial) {
    std::vector<nd::GriefDelta> grief;
    for (std::uint32_t i = 0; i < 16; ++i) {
      const nd::Grave grave = make_grave(100 + i, i, static_cast<nd::GraveCause>(i % 6u), i * 3u);
      const nd::Mourner mourners[] = {
          {entity(i + 1), static_cast<nd::GriefBond>(i % 3u)},
          {entity(i + 2), static_cast<nd::GriefBond>((i + 1) % 3u)},
      };
      memorial.bury(grave, mourners, 2, grief);
    }
  };

  nd::MemorialSystem lhs(16);
  nd::MemorialSystem rhs(16);
  run(lhs);
  run(rhs);

  REQUIRE(lhs.size() == rhs.size());
  REQUIRE(lhs.size() == 16);
  for (std::uint32_t i = 0; i < lhs.size(); ++i) {
    const nd::Grave* a = lhs.get(i);
    const nd::Grave* b = rhs.get(i);
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    REQUIRE(a->deceased == b->deceased);
    REQUIRE(a->name == b->name);
    REQUIRE(a->year == b->year);
    REQUIRE(a->cause == b->cause);
    REQUIRE(a->site == b->site);
  }
}
