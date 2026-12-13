#pragma once

// ---------------------------------------------------------------------------
// src/combat/threat/threat.hpp — угрозы и рейды (M7-THREAT-02).
//
// Зона: src/combat/threat/** (AGENTS.md §2). Контракты:
// include/contracts/core.hpp (Rng/Tick/Vec3i/EntityId) и
// include/contracts/world.hpp (тайловые координаты). Контракты не меняются:
// угрозы — модульный слой поверх боя, а не часть замороженного combat.hpp.
//
// Назначение (docs/SPEC.md §13, docs/SETTING.md §8):
//   * генерация волн: банды, дроны, мутанты, ЧВК;
//   * масштаб зависит от богатства, населения, известности и региона;
//   * состав волны (разведка/бойцы/тяжёлые/поддержка) детерминирован;
//   * спавн у края участка, цель волны — склад, жители или турели;
//   * сценарии: налёт, засада, осада;
//   * таймеры и кулдауны между волнами;
//   * предупреждение: волна видна до выхода на цель (warning lead);
//   * без рендера, без глобального состояния, без внешних зависимостей.
//
// Модель времени: tick() вызывается 1 Гц (одна игровая секунда). Базовый тик
// симуляции — 20 Гц (core.hpp kBaseTickHz), поэтому внутренние таймеры волны
// (spawn/arrive/expire) хранятся в БАЗОВЫХ тиках, а логический счётчик
// ThreatSystem::tick_count() — в секундах. Так волна стыкуется с остальными
// системами без пересчёта частот на каждом вызове.
//
// Детерминизм: единственный nd::Rng внутри системы; порядок вызовов rng
// фиксирован (фракция -> сценарий -> тип цели -> позиция цели -> край спавна ->
// координаты -> разброс силы). При одном seed и одинаковой последовательности
// входов/тиков результат побитово повторяем независимо от скорости симуляции.
//
// Ёмкости фиксированные, горячий путь tick() не аллоцирует: 128 волн
// одновременно, 1000 юнитов в живых волнах, 64 зарегистрированные цели,
// до 32 юнитов в волне.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/world.hpp"

namespace nd {

using ThreatWaveId = std::uint16_t;
inline constexpr ThreatWaveId kInvalidThreatWave = 0;

// Волны одновременно и юниты в них (задача: 100 волн / 1000 юнитов).
inline constexpr std::size_t kMaxThreatWaves = 128;
inline constexpr std::uint32_t kMaxLiveUnits = 1000;
inline constexpr std::uint16_t kMaxUnitsPerWave = 32;

// Зарегистрированные цели рейда. Регистрация — не горячий путь, поэтому
// std::vector (аллокация только при set_targets/add_target, не в tick()).
inline constexpr std::size_t kMaxRaidTargets = 64;

// Угрозы тикают 1 Гц: один тик = kBaseTickHz базовых тиков симуляции.
inline constexpr std::uint32_t kThreatTicksPerSecond = kBaseTickHz;

inline constexpr std::uint32_t kDefaultRaidCooldownS = 90;
inline constexpr std::uint32_t kMinRaidCooldownS = 30;
inline constexpr std::uint32_t kDefaultWaveLifetimeS = 120;

// Минимальный разрыв между появлением волны и её выходом на цель. В этом окне
// предупреждение активно: UI/лог успевают показать угрозу до атаки.
inline constexpr std::uint32_t kDefaultRaidWarningS = 20;
inline constexpr std::uint32_t kMinRaidWarningS = 5;

// Роли внутри волны (состав). Стабильные значения для save/UI.
inline constexpr std::size_t kThreatUnitRoleCount = 4;

// Кто пришёл (docs/SPEC.md §13). Стабильные значения для save/UI.
enum class ThreatFaction : std::uint8_t {
  Bandits = 0,     // рейдеры и банды
  Drones = 1,      // дроны-рои
  Mutants = 2,     // мутанты
  Mercenaries = 3, // ЧВК / военные
  Count = 4,
};

// Как пришли: налёт, засада, осада.
enum class RaidStyle : std::uint8_t {
  Raid = 0,
  Ambush = 1,
  Siege = 2,
  Count = 3,
};

// Что атакуют: склад, жители, турели.
enum class RaidTargetKind : std::uint8_t {
  Depot = 0,
  Residents = 1,
  Turrets = 2,
  Count = 3,
};

// Из кого состоит волна. Разведка идёт впереди, бойцы держат линию, тяжёлые
// ломают оборону, поддержка прикрывает/чинит. Разбиение по ролям считается
// арифметически (без RNG), поэтому состав воспроизводим при том же плане.
enum class ThreatUnitRole : std::uint8_t {
  Scout = 0,
  Grunt = 1,
  Heavy = 2,
  Support = 3,
  Count = 4,
};

static_assert(kThreatUnitRoleCount == static_cast<std::size_t>(ThreatUnitRole::Count),
              "kThreatUnitRoleCount must match ThreatUnitRole::Count");

using ThreatComposition = std::array<std::uint16_t, kThreatUnitRoleCount>;

// Сумма ролей. Для валидной волны всегда равна ThreatWave::units.
inline std::uint16_t composition_units(const ThreatComposition& composition) noexcept {
  std::uint32_t total = 0;
  for (std::uint16_t role_units : composition) {
    total += role_units;
  }
  return static_cast<std::uint16_t>(total);
}

// Насколько опасен регион (docs/SPEC.md §13: масштаб зависит от региона).
enum class ThreatRegion : std::uint8_t {
  Safe = 0,
  Frontier = 1,
  Contested = 2,
  Wasteland = 3,
  Count = 4,
};

// Входные данные оценки угрозы. `wealth` — абстрактная стоимость удержания
// (еда, товары, инструменты вместе), `population` — число жителей/рабочих,
// `notoriety` — 0..100 (слухи, войны, репутация у фракций), `region` —
// опасность местности. Богатство и население притягивают более сильные рейды:
// есть что взять и кого грабить.
struct ThreatInputs {
  float wealth = 0.0f;
  float population = 0.0f;
  float notoriety = 0.0f;
  ThreatRegion region = ThreatRegion::Safe;
};

// Настройки таймеров. Значения санитизируются в configure().
// `warning_s` — минимальное время от появления волны до выхода на цель.
struct ThreatConfig {
  std::uint32_t base_cooldown_s = kDefaultRaidCooldownS;
  std::uint32_t min_cooldown_s = kMinRaidCooldownS;
  std::uint32_t lifetime_s = kDefaultWaveLifetimeS;
  std::uint32_t warning_s = kDefaultRaidWarningS;
};

// Решение о рейде до появления живых юнитов. plan_raid() заполняет план и
// потребляет RNG; spawn() превращает план в ThreatWave и списывает кулдаун.
// Разделение нужно тестам и save/replay: видно, ЧТО решили и ПОЧЕМУ.
struct RaidPlan {
  ThreatFaction faction = ThreatFaction::Bandits;
  RaidStyle style = RaidStyle::Raid;
  RaidTargetKind target_kind = RaidTargetKind::Depot;
  Vec3i origin{};    // точка спавна у края участка (тайлы)
  Vec3i objective{}; // цель волны (тайлы)
  std::uint16_t units = 1;
  // Разбиение units по ролям; сумма ролей == units.
  ThreatComposition composition{};
  std::uint16_t tier = 0;       // суммарный масштаб: wealth+population+notoriety+region
  std::uint32_t cooldown_s = 0; // пауза после этой волны
  std::uint32_t warning_s = 0;  // минимум от спавна до выхода на цель
  std::uint32_t prep_s = 0;     // от спавна до выхода на цель (>= warning_s)
  std::uint32_t lifetime_s = 0; // сколько волна живёт после выхода на цель
};

// Живая волна. `arrive_tick` — конец подготовки (для осады дольше), после
// которого волна считается вышедшей на цель; `expire_tick` — снятие волны,
// при котором освобождаются и слот, и юниты.
struct ThreatWave {
  bool active = false;
  ThreatWaveId id = kInvalidThreatWave;
  ThreatFaction faction = ThreatFaction::Bandits;
  RaidStyle style = RaidStyle::Raid;
  RaidTargetKind target_kind = RaidTargetKind::Depot;
  Vec3i origin{};
  Vec3i objective{};
  std::uint16_t units = 0;
  // Состав волны; сумма ролей == units.
  ThreatComposition composition{};
  Tick spawn_tick = 0;  // базовые тики: волна появилась и уже видна
  Tick arrive_tick = 0; // базовые тики: выход на цель (атака)
  Tick expire_tick = 0; // базовые тики: снятие волны
};

// Снимок предупреждения о ближайшей волне, которая ещё не вышла на цель.
// `spotted_tick < attack_tick` всегда; UI/лог обязан показать его до атаки.
struct RaidWarning {
  bool active = false;
  ThreatWaveId wave_id = kInvalidThreatWave;
  ThreatFaction faction = ThreatFaction::Bandits;
  RaidStyle style = RaidStyle::Raid;
  RaidTargetKind target_kind = RaidTargetKind::Depot;
  Vec3i origin{};
  Vec3i objective{};
  std::uint16_t units = 0;
  Tick spotted_tick = 0; // базовые тики появления (= ThreatWave::spawn_tick)
  Tick attack_tick = 0;  // базовые тики выхода на цель (= arrive_tick)
};

// Система угроз. Один экземпляр — одно состояние мира; глобальных переменных
// нет. tick() — горячий путь: фиксированные массивы, без аллокаций.
class ThreatSystem {
public:
  ThreatSystem() noexcept;

  // Детерминированный seed (splitmix64 -> nd::Rng). Один и тот же seed на
  // одинаковой последовательности вызовов даёт одинаковые волны.
  void set_seed(std::uint64_t seed) noexcept;

  void configure(const ThreatConfig& config) noexcept;
  const ThreatConfig& config() const noexcept {
    return config_;
  }

  // Оценка угрозы. notoriety клампится в 0..100; wealth и population — в >= 0.
  void set_inputs(const ThreatInputs& inputs) noexcept;
  const ThreatInputs& inputs() const noexcept {
    return inputs_;
  }

  // Границы участка для спавна у края. Координаты нормализуются (min/max).
  void set_bounds(Vec3i min, Vec3i max) noexcept;

  // Цели рейда. `add_target` возвращает false, если цели нет места.
  bool add_target(RaidTargetKind kind, Vec3i pos);
  void set_targets(const std::vector<std::pair<RaidTargetKind, Vec3i>>& targets);
  void clear_targets() noexcept;
  std::size_t target_count() const noexcept {
    return targets_.size();
  }

  // Один тик 1 Гц. Истекает старые волны, затем при готовом кулдауне и
  // свободной ёмкости строит план и спавнит волну. Не блокирует, не бросает.
  void tick() noexcept;

  // План следующего рейда без спавна (потребляет RNG). false — целей нет.
  bool plan_raid(RaidPlan& out);

  // Превращает план в волну. Возвращает id или kInvalidThreatWave, если нет
  // слота/ёмкости. Сам по себе кулдаун не проверяет — это делает tick().
  ThreatWaveId spawn(const RaidPlan& plan) noexcept;

  // Волна дошла до цели / уничтожена / ушла. Освобождает юниты и слот.
  bool resolve_wave(ThreatWaveId id) noexcept;

  // Чтение состояния. Никаких аллокаций.
  std::size_t wave_count() const noexcept;
  const ThreatWave* find_wave(ThreatWaveId id) const noexcept;
  const std::array<ThreatWave, kMaxThreatWaves>& waves() const noexcept {
    return waves_;
  }
  std::uint32_t live_units() const noexcept {
    return live_units_;
  }
  std::uint32_t spawned_total() const noexcept {
    return spawned_total_;
  }
  std::uint32_t resolved_total() const noexcept {
    return resolved_total_;
  }
  std::uint32_t expired_total() const noexcept {
    return expired_total_;
  }

  Tick tick_count() const noexcept {
    return tick_;
  } // в секундах
  Tick current_base_tick() const noexcept; // в базовых тиках
  Tick next_wave_tick() const noexcept {
    return next_wave_tick_;
  } // базовые тики

  // Предупреждение о ближайшей волне, которая ещё не вышла на цель.
  // `false` — предупреждать не о чем (волн нет или все уже атакуют).
  // Заполняет `out` только при true; выбор детерминирован: сначала ближайший
  // attack_tick, затем меньший id. Аллокаций нет.
  bool next_warning(RaidWarning& out) const noexcept;
  bool warning_active() const noexcept;
  std::uint32_t warned_total() const noexcept {
    return warned_total_;
  }

  // Масштаб (богатство/население/известность/регион) без RNG — для UI и тестов.
  static std::uint16_t threat_tier(const ThreatInputs& inputs) noexcept;

  // Состав волны: units разложены по ролям. Чистая арифметика, без RNG;
  // сумма ролей всегда равна units (кроме units == 0).
  static ThreatComposition wave_composition(ThreatFaction faction, std::uint16_t units,
                                            std::uint16_t tier) noexcept;

private:
  struct RaidTarget {
    RaidTargetKind kind = RaidTargetKind::Depot;
    Vec3i pos{};
  };

  std::size_t pick_weighted(const std::uint8_t* weights, std::size_t count);
  Vec3i pick_objective(RaidTargetKind kind);
  Vec3i edge_origin(Vec3i objective);
  std::size_t free_slot() const noexcept;
  void expire_waves(Tick now) noexcept;

  ThreatConfig config_{};
  ThreatInputs inputs_{};
  Rng rng_{};
  ThreatWaveId next_id_ = 1;

  std::array<ThreatWave, kMaxThreatWaves> waves_{};
  std::vector<RaidTarget> targets_;

  Vec3i bounds_min_{-32, -32, 0};
  Vec3i bounds_max_{32, 32, 4};

  Tick tick_ = 0;           // секунды
  Tick next_wave_tick_ = 0; // базовые тики
  std::uint32_t live_units_ = 0;
  std::uint32_t spawned_total_ = 0;
  std::uint32_t resolved_total_ = 0;
  std::uint32_t expired_total_ = 0;
  std::uint32_t warned_total_ = 0;
};

} // namespace nd
