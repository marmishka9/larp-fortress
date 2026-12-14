#pragma once

// ---------------------------------------------------------------------------
// src/sim/animals/animals.hpp — животные: приручение, голод и охрана
// (M31-ANIMALS-01).
//
// Зона: src/sim/animals/** (AGENTS.md §2). Контракты не меняются: модуль
// использует только EntityId/Vec3i из include/contracts/core.hpp. Контракт
// include/contracts/entities.hpp (Rng/Tick/Mood/Health) прочитан для сверки
// типов, но собственный Animal — это плоская запись зоны sim, а не ECS-
// компонент entities: так система остаётся независимой от ECS-адаптера.
//
// Модель:
//   * Animal — одна запись животного. health01/hunger01/tameness01 — доли
//     0..1. hunger01 растёт от голода и падает от кормления, tameness01 растёт
//     только от кормления; `tame` ставится один раз при достижении
//     AnimalParams::tame_threshold и больше не снимается. `guarding` — флаг
//     активной охраны (домашняя собака).
//   * AnimalSystem хранит вектор животных и не имеет глобального состояния.
//     add/remove/find — регистрация и поиск; feed — насыщение и приручение;
//     tick_day — голод, потеря здоровья и удаление погибших; guard_alert —
//     ближайший хищник в радиусе охраны.
//   * Детерминизм: случайности нет, Rng не нужен. Порядок обхода — порядок
//     добавления (вектор), при равной дистанции guard_alert выбирает меньший
//     сырой EntityId. Никаких хеш-таблиц и адресов памяти.
//   * Бюджет (docs/PERFORMANCE.md §2, «растения и животные»): tick_day для
//     1000 животных не аллоцирует и укладывается в < 2 мс Debug
//     (tests/sim/animals/test_animals.cpp). Вектор не имеет жёсткого потолка;
//     500 животных — оценка памяти из docs/PERFORMANCE.md §4.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

// Вид животного. Значения стабильны, только дописывать перед Count.
enum class AnimalKind : std::uint8_t {
  Goat = 0,
  Chicken = 1,
  Dog = 2,
  Wolf = 3,
  Count = 4,
};

// Роль в хозяйстве: скот, охранник двора или дикий зверь.
enum class AnimalRole : std::uint8_t {
  Livestock = 0,
  Guard = 1,
  Wild = 2,
};

// Настройки животноводства. Все поля неотрицательные и санитизируются в
// AnimalSystem::set_params: NaN/отрицательные доли становятся 0 (см.
// исключение для tame_threshold ниже). Радиус охраны — в ТАЙЛАХ, евклидово
// расстояние по Vec3i.
struct AnimalParams {
  float hunger_per_day = 0.5f;      // +доля голода за игровой день
  float health_loss_hungry = 0.25f; // -доля здоровья за день полного голода
  float feed_tameness_gain = 0.25f; // +доля приручения за единицу корма
  // -доля голода за единицу корма: feed снижает hunger01 на amount * это.
  float feed_hunger_reduction = 0.5f;
  // Порог, после которого tame = true. Санитизация (M32-ANIMALS-03):
  //   * NaN или <= 0 — порог сбрасывается в kDefaultTameThreshold (0.5),
  //     иначе 0/NaN делали бы всех животных ручными сразу;
  //   * 0 < value < kMinTameThreshold — поднимается до kMinTameThreshold;
  //   * > 1 — зажимается в 1.0.
  float tame_threshold = 1.0f;
  float guard_radius = 12.0f; // радиус охраны, тайлы
};

// Одна запись животного. Поля расположены в порядке задачи: id/kind/role
// первыми, затем изменяемое состояние и позиция.
struct Animal {
  EntityId id = kNoEntity;
  AnimalKind kind = AnimalKind::Goat;
  AnimalRole role = AnimalRole::Livestock;
  float health01 = 1.0f;
  float hunger01 = 0.0f;
  float tameness01 = 0.0f;
  bool tame = false;
  bool guarding = false;
  Vec3i pos{};
};

// Полное голодное состояние: при hunger01 >= этого значения здоровье
// убывает на AnimalParams::health_loss_hungry за игровой день.
inline constexpr float kAnimalStarvingHunger01 = 1.0f;

// Минимальный допустимый порог приручения: tiny, но > 0, чтобы животное с
// нулевым tameness не считалось ручным «по ошибке конфигурации».
inline constexpr float kMinTameThreshold = 0.05f;

// Куда сбрасывается невалидный (NaN или <= 0) tame_threshold. Это безопасный
// дефолт, а не минимум: при tameness01 = 0 животное остаётся диким.
inline constexpr float kDefaultTameThreshold = 0.5f;

// Сырое значение EntityId: сравнение и tie-break идут по стабильному uint32.
inline constexpr std::uint32_t animal_raw_id(EntityId id) noexcept {
  return static_cast<std::uint32_t>(id);
}

// Состояние животных колонии. Значимый value-type, глобального состояния нет.
class AnimalSystem {
public:
  AnimalSystem() = default;
  explicit AnimalSystem(AnimalParams params) noexcept;

  const AnimalParams& params() const noexcept {
    return params_;
  }
  // Настройки санитизируются: отрицательные/NaN доли становятся 0;
  // feed_hunger_reduction — тоже >= 0; tame_threshold поднимается до
  // kMinTameThreshold, а NaN/<= 0 сбрасывается в kDefaultTameThreshold.
  void set_params(AnimalParams params) noexcept;

  // --- регистрация -------------------------------------------------------
  // false: kNoEntity, kind == AnimalKind::Count или такой id уже есть.
  // Доли health01/hunger01/tameness01 зажимаются в 0..1; если tameness01 уже
  // достиг порога, tame выставляется сразу. Указатель из find() валиден до
  // следующей мутации animals().
  bool add(const Animal& animal);
  // false, если животного с таким id нет.
  bool remove(EntityId id);

  const Animal* find(EntityId id) const noexcept;
  Animal* find(EntityId id) noexcept;

  // --- кормление и приручение -------------------------------------------
  // amount > 0 — единицы корма. hunger01 -= amount * feed_hunger_reduction,
  // tameness01 += amount * feed_tameness_gain; оба зажимаются в 0..1, поэтому
  // насыщение не уходит ниже 0, а tameness не выше 1. При достижении
  // tame_threshold ставится tame = true (один раз, назад не снимается).
  // false: нет животного или amount <= 0.
  bool feed(EntityId id, float amount);

  // --- игровой день ------------------------------------------------------
  // days <= 0/NaN — no-op. Каждому животному: hunger01 растёт на
  // hunger_per_day * days; при полном голоде health01 падает на
  // health_loss_hungry * days. Животные с health01 <= 0 удаляются (порядок
  // оставшихся сохраняется). Аллокаций нет.
  void tick_day(float days);

  // --- охрана ------------------------------------------------------------
  // Домашняя собака-охранник: найдено, role == Guard, tame, guarding,
  // health01 > 0.
  bool is_guard(EntityId id) const noexcept;

  // Ближайший хищник из `predators` в радиусе AnimalParams::guard_radius
  // вокруг позиции охранника. Все элементы spans считаются кандидатами;
  // сам охранник, kNoEntity и мёртвые (health01 <= 0) пропускаются. При
  // равной дистанции побеждает меньший сырой EntityId. kNoEntity — если
  // охранник невалиден, радиус <= 0 или хищников в радиусе нет.
  EntityId guard_alert(EntityId guard, std::span<const Animal> predators) const noexcept;

  // --- чтение ------------------------------------------------------------
  const std::vector<Animal>& animals() const noexcept {
    return animals_;
  }
  std::size_t size() const noexcept {
    return animals_.size();
  }
  bool empty() const noexcept {
    return animals_.empty();
  }

  void clear() noexcept {
    animals_.clear();
  }

  // Оценка owned-памяти (ёмкость вектора), байты.
  std::size_t memory_bytes() const noexcept;

private:
  AnimalParams params_{};
  std::vector<Animal> animals_;
};

} // namespace nd
