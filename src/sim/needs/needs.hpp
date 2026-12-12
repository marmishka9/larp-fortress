#pragma once

// ---------------------------------------------------------------------------
// src/sim/needs/needs.hpp — потребности жителя (M5-NEEDS-01).
//
// Зона: src/sim/needs/** (AGENTS.md §2). Контракт: include/contracts/sim.hpp,
// данные: include/contracts/data.hpp.
//
// Единицы и хранение:
//   * логическая шкала потребности — 0..100 (docs/SPEC.md §6.1);
//   * контрактный nd::Needs хранит байт 0..255 (255 = «полон»), поэтому
//     граница между логикой и хранением идёт через need_value/set_need_value;
//   * ставка падения — NeedRate::per_game_hour из data.hpp, тоже 0..100 за
//     игровой час. Игровые сутки = 24 игровых часа = 1200 тиков при 20 Гц
//     (docs/SPEC.md §6.1, contracts/core.hpp: Clock).
//
// Глобального состояния нет: все функции принимают состояние жителя
// параметром. NeedsSystem — только безсостоятельная обёртка над нормами
// (NeedRates), чтобы система могла жить в SystemDesc::user.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>

#include "contracts/data.hpp"
#include "contracts/sim.hpp"

namespace nd {

inline constexpr float kNeedMin = 0.0f;
inline constexpr float kNeedMax = 100.0f;
inline constexpr float kNeedStorageMax = 255.0f;

// Игровые сутки: 24 игровых часа = 60 реальных секунд на ×1 = 1200 тиков.
inline constexpr float kGameHoursPerDay = 24.0f;
inline constexpr float kGameDayRealSeconds = 60.0f;

inline constexpr std::size_t kNeedCount = static_cast<std::size_t>(NeedKind::Count);
using NeedArray = std::array<float, kNeedCount>;

// Логическое значение потребности 0..100. Для NeedKind::Count возвращает 0.
float need_value(const Needs& needs, NeedKind kind) noexcept;

// Записывает значение в контрактное хранилище: clamp 0..100, затем линейное
// отображение в байт 0..255 (round). NaN и отрицательные значения дают 0.
// Для NeedKind::Count — no-op.
void set_need_value(Needs& needs, NeedKind kind, float value) noexcept;

NeedArray need_values(const Needs& needs) noexcept;
void set_need_values(Needs& needs, const NeedArray& values) noexcept;

// Нормы падения потребностей. Индекс — NeedKind, значение — пункты 0..100 за
// игровой час. Отрицательные и нечисловые нормы приводятся к 0.
struct NeedRates {
  NeedArray per_game_hour{};

  // Значения по docs/SPEC.md §6.1 (за игровой день, переведено в час):
  // голод 25, жажда 40, сон 30, гигиена 20, общение 30, отдых 25;
  // комфорт и безопасность меняются средой/событиями, поэтому их норма 0.
  static NeedRates defaults() noexcept;

  // Нормы существа: start = defaults(), затем переопределение тем, что задано
  // в CreatureDef::need_rates. Отсутствующие потребности остаются дефолтными.
  static NeedRates from_creature(const CreatureDef& def) noexcept;

  float rate(NeedKind kind) const noexcept;
  void set_rate(NeedKind kind, float value) noexcept;
};

// Перевод реального времени в игровые часы: 60 с == 24 игровых часа.
// Отрицательное/нечисловое значение даёт 0.
float game_hours_from_real_seconds(float seconds) noexcept;

// Пороги «плохо» для голода/жажды/сна. Значение строго ниже порога считается
// сработавшим: это оставляет 30.0 нейтральным, а 29.9 — уже «голоден».
struct NeedThresholds {
  float hunger = 30.0f;
  float thirst = 30.0f;
  float sleep = 30.0f;
};

struct NeedFlags {
  bool hungry = false;
  bool thirsty = false;
  bool tired = false;

  bool any() const noexcept {
    return hungry || thirsty || tired;
  }
};

NeedFlags need_flags(const Needs& needs, const NeedThresholds& thresholds = {}) noexcept;

// Основная операция: уменьшает каждую потребность на rate * game_hours и
// зажимает результат в 0..100. game_hours <= 0 или NaN — no-op.
//
// Частота: вызывайте на частоте потребностей (SystemRate::Hz1, шаг ~0.4
// игрового часа), как в docs/PERFORMANCE.md §2. Контрактное хранилище —
// байт 0..255, поэтому на каждом вызове падение меньше 1/255 логической
// шкалы теряется на округлении; шаг в час/сутки (тесты, события) этого
// ограничения не имеет.
void tick_needs(Needs& needs, const NeedRates& rates, float game_hours) noexcept;

// Безсостоятельная система для регистрации в планировщике. Нормы хранятся в
// объекте, состояние жителя приходит параметром — глобальных переменных нет.
class NeedsSystem {
public:
  NeedsSystem() = default;
  explicit NeedsSystem(NeedRates rates) noexcept : rates_(rates) {}

  const NeedRates& rates() const noexcept {
    return rates_;
  }
  void set_rates(NeedRates rates) noexcept {
    rates_ = rates;
  }

  void tick(Needs& needs, float game_hours) const noexcept {
    tick_needs(needs, rates_, game_hours);
  }

  NeedFlags flags(const Needs& needs, const NeedThresholds& thresholds = {}) const noexcept {
    return need_flags(needs, thresholds);
  }

private:
  NeedRates rates_ = NeedRates::defaults();
};

} // namespace nd
