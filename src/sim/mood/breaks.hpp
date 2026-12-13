#pragma once

// ---------------------------------------------------------------------------
// src/sim/mood/breaks.hpp — психические срывы (M5-MOOD-02).
//
// Зона: src/sim/mood/** (AGENTS.md §2). Контракт include/contracts/sim.hpp не
// меняется: типы срыва и состояние жителя живут в этой зоне, как ThoughtBuffer.
//
// Модель (docs/SPEC.md §6.3–6.4):
//   * срыв запускают триггеры: стресс 80..100, критический голод (hunger ниже
//     порога) и боль (0..1, как entities::Health::pain; значение передаёт
//     модуль ран/медицины);
//   * тип детерминирован и не использует RNG: боль -> ярость; голод ->
//     ступор (при предельном стрессе -> ярость); стресс 80..94 -> паника,
//     95..99 -> уход, 100 -> ярость;
//   * длительность ограничена, зависит от типа и тяжести стресса;
//   * отдых и положительные мысли ускоряют восстановление; в конце срыва
//     стресс падает на relief_stress, затем действует пауза, чтобы срыв не
//     перезапускался на следующем же тике.
//
// Детерминизм: чистые функции от аргументов, без глобального состояния.
// ---------------------------------------------------------------------------

#include <cstdint>

#include "contracts/sim.hpp"
#include "mood.hpp"

namespace nd {

// Боль — отдельная шкала 0..1 (entities::Health::pain): в контрактных Needs
// её нет, поэтому она приходит параметром.
inline constexpr float kPainMin = 0.0f;
inline constexpr float kPainMax = 1.0f;

// Базовый тик 20 Гц, игровые сутки = 60 реальных секунд = 1200 тиков
// (docs/SPEC.md §6.1). Дублируется здесь, чтобы зона не зависела от needs.hpp.
inline constexpr Tick kTicksPerGameDay = 1200;

// Типы срыва (docs/SPEC.md §6.4). Значения стабильны: порядок не меняется.
enum class MentalBreak : std::uint8_t {
  None = 0,
  Rage = 1,   // ярость: драка, порча имущества
  Panic = 2,  // паника: метание, отказ от работы
  Stupor = 3, // ступор: замирание, истощение
  Flee = 4,   // уход: бегство в лес, попытка уйти насовсем
};

// Стабильное имя для логов, сейвов и UI. Неизвестное значение -> "none".
const char* mental_break_name(MentalBreak type) noexcept;

struct BreakTuning {
  std::int16_t break_risk = kStressBreakRisk; // 80: порог риска срыва
  std::int16_t terror = 95;                   // паника -> уход
  std::int16_t breaking = kStressMax;         // 100: предельный стресс
  float pain_crisis = 0.65f;                  // боль, достаточная для ярости
  std::uint8_t hunger_crisis = 51;            // <= 20% логической шкалы (0..255)

  // Базовая длительность срыва в игровых сутках.
  float rage_days = 0.75f;
  float panic_days = 0.5f;
  float stupor_days = 1.0f;
  float flee_days = 0.35f;

  // Максимальное удлинение за предельный стресс (доля базовой длительности).
  float severity_bonus = 0.5f;

  // Восстановление: отдых и положительные мысли ускоряют ход часов срыва.
  float rest_recovery = 0.6f;     // +60% к скорости при отдыхе
  float thought_recovery = 0.01f; // +1% за пункт суммы положительных мыслей
  float max_recovery = 3.0f;      // потолок ускорения

  // После срыва: разгрузка стресса и пауза до следующего срыва.
  std::int16_t relief_stress = 25;
  float cooldown_days = 0.5f;
};

// Состояние срыва одного жителя. Хранится рядом с Mood/ThoughtBuffer, а не
// внутри контракта: контракт заморожен, а состояние нужно только sim.
struct BreakState {
  MentalBreak type = MentalBreak::None;
  Tick started_tick = 0;
  Tick cooldown_until = 0;
  float duration_days = 0.0f;
  float remaining_days = 0.0f;

  bool active() const noexcept {
    return type != MentalBreak::None;
  }
};

// Выбор типа срыва по триггерам. Чистая функция, порядок проверок фиксирован:
// так тип детерминирован при равных входах. stress зажимается 0..100, pain —
// 0..1, hunger — байт 0..255 (255 = сыт).
MentalBreak break_type_for(std::int16_t stress, std::uint8_t hunger, float pain,
                           const BreakTuning& tuning = {}) noexcept;

// Длительность срыва в игровых сутках. Растёт вместе со стрессом выше порога
// риска, но ограничена (см. BreakTuning). Для None возвращает 0.
float break_duration_days(MentalBreak type, std::int16_t stress,
                          const BreakTuning& tuning = {}) noexcept;

// Сумма положительных весов мыслей (отрицательные и нулевые не в счёт).
int positive_thought_weight(const ThoughtBuffer& thoughts) noexcept;

// Множитель скорости восстановления: 1 без поддержки, выше при отдыхе и
// положительных мыслях, не больше tuning.max_recovery.
float recovery_speed(const ThoughtBuffer& thoughts, bool resting,
                     const BreakTuning& tuning = {}) noexcept;

// Запускает срыв, если триггеры сработали, срыв уже не активен и пауза после
// предыдущего срыва истекла. Возвращает true, если срыв начат в этом вызове.
bool maybe_start_break(BreakState& state, const Mood& mood, const Needs& needs, float pain,
                       Tick now, const BreakTuning& tuning = {}) noexcept;

// Тик активного срыва. remaining_days уменьшается на game_days * recovery_speed;
// когда время вышло, тип сбрасывается в None, стресс падает на relief_stress,
// а следующая попытка срыва блокируется на cooldown_days.
//
// game_days <= 0 или NaN: прогресса нет (возвращает false).
// Возвращает true, если срыв закончился именно в этом вызове.
bool tick_break(BreakState& state, Mood& mood, const ThoughtBuffer& thoughts, bool resting,
                Tick now, float game_days, const BreakTuning& tuning = {}) noexcept;

} // namespace nd
