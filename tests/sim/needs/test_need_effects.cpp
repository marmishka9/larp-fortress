// tests/sim/needs/test_need_effects.cpp — тесты M5-NEEDS-02
// (зона tests/sim/needs/**).
//
// Покрытие:
//   * полосы голода/жажды/сна 0/20/30/100 и их границы в байтах 0..255;
//   * work_speed: 1.0 без дефицита, 0.85/0.5 за слабую/сильную полосу,
//     произведение зажато в 0.2..1.0;
//   * mood_delta отрицателен при дефиците, ноль без него, усиливается при
//     плохом настроении и на грани срыва;
//   * урон здоровью только в критической полосе 0..10;
//   * apply_need_effects: clamp 0..1, отрицательный/NaN/inf dt — no-op,
//     NaN/отрицательная ставка — ноль, отсутствие NaN на выходе;
//   * satisfy_need: восстановление с clamp 0..100, no-op на отрицательном,
//     NaN/inf количестве и NeedKind::Count;
//   * детерминированность evaluate_need_effects.

#include <cmath>
#include <cstdint>
#include <limits>

#include "contracts/entities.hpp"
#include "contracts/sim.hpp"
#include "need_effects.hpp"
#include "needs.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr float kEps = 1e-4f;
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr float kInf = std::numeric_limits<float>::infinity();

bool close_to(float actual, float expected, float eps = kEps) {
  return std::fabs(actual - expected) <= eps;
}

nd::Needs needs_with(std::uint8_t hunger, std::uint8_t thirst, std::uint8_t sleep) {
  nd::Needs needs{};
  needs.hunger = hunger;
  needs.thirst = thirst;
  needs.sleep = sleep;
  return needs;
}

} // namespace

TEST_CASE("need_effects: full needs have no effect", "[sim_needs][effects]") {
  const nd::Needs needs{}; // контрактный default: 255 == 100
  const nd::Mood mood{};

  const nd::NeedEffects effects = nd::evaluate_need_effects(needs, mood);
  REQUIRE(close_to(effects.work_speed, 1.0f));
  REQUIRE(effects.mood_delta == 0);
  REQUIRE(close_to(effects.blood_loss_per_s, 0.0f));
  REQUIRE(close_to(effects.consciousness_loss_per_s, 0.0f));
  REQUIRE_FALSE(effects.starving);
  REQUIRE_FALSE(effects.dehydrated);
  REQUIRE_FALSE(effects.exhausted);
}

TEST_CASE("need_effects: threshold bands 0/20/30/100", "[sim_needs][effects]") {
  const nd::Mood mood{};

  // 100 — норма.
  nd::Needs needs{};
  nd::set_need_value(needs, nd::NeedKind::Hunger, 100.0f);
  nd::NeedEffects effects = nd::evaluate_need_effects(needs, mood);
  REQUIRE(close_to(effects.work_speed, 1.0f));
  REQUIRE(effects.mood_delta == 0);

  // 30 — ещё норма (слабая полоса строго ниже 30).
  nd::set_need_value(needs, nd::NeedKind::Hunger, 30.0f);
  effects = nd::evaluate_need_effects(needs, mood);
  REQUIRE(close_to(effects.work_speed, 1.0f));
  REQUIRE(effects.mood_delta == 0);
  REQUIRE_FALSE(effects.starving);

  // 29.9 -> байт 76 (29.8): слабая полоса.
  nd::set_need_value(needs, nd::NeedKind::Hunger, 29.9f);
  effects = nd::evaluate_need_effects(needs, mood);
  REQUIRE(close_to(effects.work_speed, 0.85f));
  REQUIRE(effects.mood_delta == -3);
  REQUIRE_FALSE(effects.starving);

  // 20 — слабая полоса (сильная строго ниже 20), не «голоден».
  nd::set_need_value(needs, nd::NeedKind::Hunger, 20.0f);
  effects = nd::evaluate_need_effects(needs, mood);
  REQUIRE(close_to(effects.work_speed, 0.85f));
  REQUIRE(effects.mood_delta == -3);
  REQUIRE_FALSE(effects.starving);

  // 15 — сильная полоса.
  nd::set_need_value(needs, nd::NeedKind::Hunger, 15.0f);
  effects = nd::evaluate_need_effects(needs, mood);
  REQUIRE(close_to(effects.work_speed, 0.5f));
  REQUIRE(effects.mood_delta == -8);
  REQUIRE(effects.starving);

  // 0 — сильная и критическая.
  nd::set_need_value(needs, nd::NeedKind::Hunger, 0.0f);
  effects = nd::evaluate_need_effects(needs, mood);
  REQUIRE(effects.starving);
  REQUIRE(effects.blood_loss_per_s > 0.0f);

  // Точные границы хранения: 50 (19.6) — сильная, 51 (20.0) — слабая.
  REQUIRE(nd::evaluate_need_effects(needs_with(50, 255, 255), mood).starving);
  REQUIRE_FALSE(nd::evaluate_need_effects(needs_with(51, 255, 255), mood).starving);
  // 76 (29.8) — слабая, 77 (30.2) — норма.
  REQUIRE(close_to(nd::evaluate_need_effects(needs_with(76, 255, 255), mood).work_speed, 0.85f));
  REQUIRE(close_to(nd::evaluate_need_effects(needs_with(77, 255, 255), mood).work_speed, 1.0f));
}

TEST_CASE("need_effects: work speed multiplies and clamps 0.2..1.0", "[sim_needs][effects]") {
  const nd::Mood mood{};

  REQUIRE(close_to(nd::evaluate_need_effects(nd::Needs{}, mood).work_speed, 1.0f));

  // Одна слабая полоса: 0.85.
  REQUIRE(close_to(nd::evaluate_need_effects(needs_with(76, 255, 255), mood).work_speed, 0.85f));

  // Две слабые + одна норма: 0.85 * 0.85 = 0.7225.
  REQUIRE(close_to(nd::evaluate_need_effects(needs_with(76, 76, 255), mood).work_speed, 0.7225f));

  // Слабая + сильная: 0.85 * 0.5 = 0.425.
  REQUIRE(close_to(nd::evaluate_need_effects(needs_with(76, 50, 255), mood).work_speed, 0.425f));

  // Три сильные: 0.125 -> зажим в 0.2.
  REQUIRE(close_to(nd::evaluate_need_effects(needs_with(50, 50, 50), mood).work_speed, 0.2f));

  // Значение всегда в границах.
  for (int byte = 0; byte <= 255; byte += 15) {
    const auto h = static_cast<std::uint8_t>(byte);
    const nd::NeedEffects effects = nd::evaluate_need_effects(needs_with(h, h, h), mood);
    REQUIRE(effects.work_speed >= nd::kNeedEffectMinWorkSpeed);
    REQUIRE(effects.work_speed <= nd::kNeedEffectMaxWorkSpeed);
  }
}

TEST_CASE("need_effects: mood delta is negative and mood-aware", "[sim_needs][effects]") {
  nd::Mood mood{};

  // Одна сильная полоса: -8.
  REQUIRE(nd::evaluate_need_effects(needs_with(50, 255, 255), mood).mood_delta == -8);

  // Одна слабая: -3.
  REQUIRE(nd::evaluate_need_effects(needs_with(76, 255, 255), mood).mood_delta == -3);

  // Все три слабые: -9.
  REQUIRE(nd::evaluate_need_effects(needs_with(76, 76, 76), mood).mood_delta == -9);

  // Уже подавленный житель (mood < 0) чувствует дефицит в 1.5 раза сильнее.
  mood.mood = -50;
  REQUIRE(nd::evaluate_need_effects(needs_with(50, 255, 255), mood).mood_delta == -12);
  REQUIRE(nd::evaluate_need_effects(needs_with(76, 255, 255), mood).mood_delta == -4);

  // На грани срыва (стресс >= 80) — ещё -2.
  mood = {};
  mood.stress = 80;
  REQUIRE(nd::evaluate_need_effects(needs_with(50, 255, 255), mood).mood_delta == -10);

  mood.mood = -50;
  REQUIRE(nd::evaluate_need_effects(needs_with(50, 255, 255), mood).mood_delta == -14);

  // Без дефицита плохое настроение не добавляет штрафа.
  mood.mood = -100;
  mood.stress = 100;
  REQUIRE(nd::evaluate_need_effects(nd::Needs{}, mood).mood_delta == 0);
}

TEST_CASE("need_effects: health damage only in the critical band", "[sim_needs][effects]") {
  const nd::Mood mood{};

  // Голод: только кровь.
  nd::NeedEffects effects = nd::evaluate_need_effects(needs_with(0, 255, 255), mood);
  REQUIRE(effects.starving);
  REQUIRE_FALSE(effects.dehydrated);
  REQUIRE_FALSE(effects.exhausted);
  REQUIRE(effects.blood_loss_per_s > 0.0f);
  REQUIRE(close_to(effects.consciousness_loss_per_s, 0.0f));

  // Жажда: кровь и сознание.
  effects = nd::evaluate_need_effects(needs_with(255, 0, 255), mood);
  REQUIRE(effects.dehydrated);
  REQUIRE(effects.blood_loss_per_s > 0.0f);
  REQUIRE(effects.consciousness_loss_per_s > 0.0f);

  // Недосып: только сознание.
  effects = nd::evaluate_need_effects(needs_with(255, 255, 0), mood);
  REQUIRE(effects.exhausted);
  REQUIRE(close_to(effects.blood_loss_per_s, 0.0f));
  REQUIRE(effects.consciousness_loss_per_s > 0.0f);

  // Все три критичны: ставки складываются.
  effects = nd::evaluate_need_effects(needs_with(0, 0, 0), mood);
  REQUIRE(close_to(effects.blood_loss_per_s, 0.005f));
  REQUIRE(close_to(effects.consciousness_loss_per_s, 0.003f));

  // Ровно 10 пунктов (байт 26) ещё критичны, 12 — уже нет.
  nd::Needs needs{};
  nd::set_need_value(needs, nd::NeedKind::Hunger, 10.0f);
  REQUIRE(nd::evaluate_need_effects(needs, mood).blood_loss_per_s > 0.0f);

  nd::set_need_value(needs, nd::NeedKind::Hunger, 12.0f);
  effects = nd::evaluate_need_effects(needs, mood);
  REQUIRE(close_to(effects.blood_loss_per_s, 0.0f));
  REQUIRE(effects.starving); // сильная полоса (< 20), но не критическая
}

TEST_CASE("need_effects: apply clamps vitals and ignores bad dt/rates", "[sim_needs][effects]") {
  nd::NeedEffects effects;
  effects.blood_loss_per_s = 0.1f;
  effects.consciousness_loss_per_s = 0.05f;

  // 2 секунды: 1.0 - 0.2 = 0.8 крови, 1.0 - 0.1 = 0.9 сознания.
  nd::Health health{};
  nd::apply_need_effects(health, effects, 2.0f);
  REQUIRE(close_to(health.blood, 0.8f));
  REQUIRE(close_to(health.consciousness, 0.9f));

  // Отрицательный, нулевой, NaN и +inf dt — no-op.
  for (const float dt : {-1.0f, 0.0f, kNaN, kInf}) {
    nd::Health unchanged{};
    nd::apply_need_effects(unchanged, effects, dt);
    REQUIRE(close_to(unchanged.blood, 1.0f));
    REQUIRE(close_to(unchanged.consciousness, 1.0f));
  }

  // Отрицательная и NaN ставка не лечат и не вредят.
  nd::NeedEffects bad;
  bad.blood_loss_per_s = -5.0f;
  bad.consciousness_loss_per_s = kNaN;
  nd::Health healed{};
  healed.blood = 0.5f;
  healed.consciousness = 0.5f;
  nd::apply_need_effects(healed, bad, 1.0f);
  REQUIRE(close_to(healed.blood, 0.5f));
  REQUIRE(close_to(healed.consciousness, 0.5f));

  // Clamp снизу: огромная доза и большой dt дают 0, а не отрицательное.
  nd::Health drained{};
  nd::NeedEffects lethal;
  lethal.blood_loss_per_s = 5.0f;
  lethal.consciousness_loss_per_s = 5.0f;
  nd::apply_need_effects(drained, lethal, 1000.0f);
  REQUIRE(drained.blood == 0.0f);
  REQUIRE(drained.consciousness == 0.0f);

  // Clamp сверху для испорченного входного значения.
  nd::Health over{};
  over.blood = 1.5f;
  over.consciousness = -0.5f;
  nd::apply_need_effects(over, nd::NeedEffects{}, 1.0f);
  REQUIRE(over.blood == 1.0f);
  REQUIRE(over.consciousness == 0.0f);

  // NaN во входном Health нормализуется в 0, на выходе NaN не появляется.
  nd::Health broken{};
  broken.blood = kNaN;
  broken.consciousness = kNaN;
  nd::apply_need_effects(broken, effects, 1.0f);
  REQUIRE(std::isfinite(broken.blood));
  REQUIRE(std::isfinite(broken.consciousness));
  REQUIRE(broken.blood == 0.0f);
  REQUIRE(broken.consciousness == 0.0f);
}

TEST_CASE("need_effects: satisfy_need restores and clamps 0..100", "[sim_needs][effects]") {
  nd::Needs needs{};
  nd::set_need_value(needs, nd::NeedKind::Hunger, 0.0f);

  nd::satisfy_need(needs, nd::NeedKind::Hunger, 40.0f);
  REQUIRE(close_to(nd::need_value(needs, nd::NeedKind::Hunger), 40.0f, 1.0f));

  // Clamp сверху.
  nd::satisfy_need(needs, nd::NeedKind::Hunger, 500.0f);
  REQUIRE(nd::need_value(needs, nd::NeedKind::Hunger) == 100.0f);

  // Отрицательное, нулевое, NaN и +inf количество — no-op.
  nd::set_need_value(needs, nd::NeedKind::Thirst, 25.0f);
  const float before = nd::need_value(needs, nd::NeedKind::Thirst);
  for (const float amount : {-10.0f, 0.0f, kNaN, kInf}) {
    nd::satisfy_need(needs, nd::NeedKind::Thirst, amount);
    REQUIRE(close_to(nd::need_value(needs, nd::NeedKind::Thirst), before));
  }

  // NeedKind::Count — no-op, без выхода за массив.
  const nd::Needs snapshot = needs;
  nd::satisfy_need(needs, nd::NeedKind::Count, 50.0f);
  REQUIRE(nd::need_value(needs, nd::NeedKind::Hunger) ==
          nd::need_value(snapshot, nd::NeedKind::Hunger));
  REQUIRE(nd::need_value(needs, nd::NeedKind::Thirst) ==
          nd::need_value(snapshot, nd::NeedKind::Thirst));

  // Сон и питьё восстанавливаются той же операцией.
  nd::set_need_value(needs, nd::NeedKind::Sleep, 5.0f);
  nd::satisfy_need(needs, nd::NeedKind::Sleep, 60.0f);
  REQUIRE(close_to(nd::need_value(needs, nd::NeedKind::Sleep), 65.0f, 1.0f));
}

TEST_CASE("need_effects: evaluation is deterministic", "[sim_needs][effects]") {
  const nd::Needs needs = needs_with(10, 76, 0);
  nd::Mood mood{};
  mood.mood = -30;
  mood.stress = 70;

  const nd::NeedEffects first = nd::evaluate_need_effects(needs, mood);
  for (int i = 0; i < 100; ++i) {
    const nd::NeedEffects again = nd::evaluate_need_effects(needs, mood);
    REQUIRE(again.work_speed == first.work_speed);
    REQUIRE(again.mood_delta == first.mood_delta);
    REQUIRE(again.blood_loss_per_s == first.blood_loss_per_s);
    REQUIRE(again.consciousness_loss_per_s == first.consciousness_loss_per_s);
    REQUIRE(again.starving == first.starving);
    REQUIRE(again.dehydrated == first.dehydrated);
    REQUIRE(again.exhausted == first.exhausted);
  }
}
