// src/sim/animals/animals.cpp — животные: приручение, голод, охрана, выпас
// (M31-ANIMALS-01 … M44-ANIMALS-06).
//
// Зона: src/sim/animals/** (AGENTS.md §2). Контракты: contracts/core.hpp
// (EntityId, Vec3i). Ни RNG, ни скрытого/глобального состояния: при одинаковой
// истории вызовов результат побайтово одинаков. tick_day проходит вектор один
// раз и уплотняет его на месте (erase без выделения памяти), поэтому 1000
// животных укладываются в бюджет < 2 мс Debug. graze/graze_all не аллоцируют:
// они только записывают Animal::pasture01, а голод меняет tick_day.

#include "animals.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>

namespace nd {

namespace {

// Доля 0..1. NaN и отрицательные значения становятся 0, > 1 — единицей.
float clamp01(float value) noexcept {
  if (!(value > 0.0f)) {
    return 0.0f;
  }
  if (value > 1.0f) {
    return 1.0f;
  }
  return value;
}

float sanitize_nonnegative(float value) noexcept {
  return value > 0.0f ? value : 0.0f;
}

// Порог приручения (M32-ANIMALS-03). NaN и <= 0 недопустимы: при нуле
// tameness01 >= 0 всегда, и все животные становились бы ручными. Такой вход
// сбрасывается в kDefaultTameThreshold, а (0, kMinTameThreshold) поднимается
// до kMinTameThreshold; больше единицы — зажимается.
float sanitize_tame_threshold(float value) noexcept {
  if (!(value > 0.0f)) {
    return kDefaultTameThreshold;
  }
  if (value < kMinTameThreshold) {
    return kMinTameThreshold;
  }
  if (value > 1.0f) {
    return 1.0f;
  }
  return value;
}

AnimalParams sanitize_params(AnimalParams params) noexcept {
  params.hunger_per_day = sanitize_nonnegative(params.hunger_per_day);
  // Выпас за день не может быть слабее дневного голода (M44-ANIMALS-06): иначе
  // скот на ПОЛНОМ пастбище всё равно медленно голодал бы, и обещание
  // «пастбище кормит» зависело бы от конфигурации. Поэтому поле сначала
  // санитизируется как неотрицательное, затем поднимается до hunger_per_day.
  params.graze_hunger_per_day = sanitize_nonnegative(params.graze_hunger_per_day);
  if (params.graze_hunger_per_day < params.hunger_per_day) {
    params.graze_hunger_per_day = params.hunger_per_day;
  }
  params.health_loss_hungry = sanitize_nonnegative(params.health_loss_hungry);
  params.feed_tameness_gain = sanitize_nonnegative(params.feed_tameness_gain);
  params.feed_hunger_reduction = sanitize_nonnegative(params.feed_hunger_reduction);
  params.tame_threshold = sanitize_tame_threshold(params.tame_threshold);
  params.guard_radius = sanitize_nonnegative(params.guard_radius);
  params.breed_cooldown_days = sanitize_nonnegative(params.breed_cooldown_days);
  params.breed_hunger_max = clamp01(params.breed_hunger_max);
  return params;
}

// Целые единицы продукции за tick: дробный день единиц не даёт. Верхняя
// граница защищает static_cast от огромного/бесконечного days.
std::uint32_t whole_units_for_days(float days) noexcept {
  if (!(days >= 1.0f)) {
    return 0;
  }
  constexpr float kMaxUnitsPerAnimal = 1.0e6f;
  const float capped = days < kMaxUnitsPerAnimal ? days : kMaxUnitsPerAnimal;
  return static_cast<std::uint32_t>(capped);
}

// Сложение счётчиков продукции с насыщением вместо переполнения.
void saturating_add(std::uint32_t& total, std::uint32_t amount) noexcept {
  constexpr std::uint32_t kMax = std::numeric_limits<std::uint32_t>::max();
  total = amount > kMax - total ? kMax : total + amount;
}

// Скот, который пасётся (M41-ANIMALS-05): роль Livestock и вид Goat/Chicken.
// Собаки, волки и любые не-скотоводческие роли не пасутся.
bool is_grazer(const Animal& animal) noexcept {
  return animal.role == AnimalRole::Livestock &&
         (animal.kind == AnimalKind::Goat || animal.kind == AnimalKind::Chicken);
}

} // namespace

AnimalSystem::AnimalSystem(AnimalParams params) noexcept : params_(sanitize_params(params)) {}

void AnimalSystem::set_params(AnimalParams params) noexcept {
  params_ = sanitize_params(params);
}

bool AnimalSystem::add(const Animal& animal) {
  if (animal.id == kNoEntity ||
      static_cast<std::uint8_t>(animal.kind) >= static_cast<std::uint8_t>(AnimalKind::Count)) {
    return false;
  }
  if (find(animal.id) != nullptr) {
    return false;
  }

  Animal copy = animal;
  copy.health01 = clamp01(copy.health01);
  copy.hunger01 = clamp01(copy.hunger01);
  copy.tameness01 = clamp01(copy.tameness01);
  // Пастбище — доля 0..1 и только у скота (M44-ANIMALS-06): собака/волк с
  // ненулевым pasture01 из сейва не должна «пастись» в tick_day.
  copy.pasture01 = is_grazer(copy) ? clamp01(copy.pasture01) : 0.0f;
  // Уже приручённое животное не «дичает»: tame только поднимается.
  if (copy.tameness01 >= params_.tame_threshold) {
    copy.tame = true;
  }
  animals_.push_back(copy);
  return true;
}

bool AnimalSystem::remove(EntityId id) {
  for (std::size_t i = 0; i < animals_.size(); ++i) {
    if (animals_[i].id == id) {
      animals_.erase(animals_.begin() + static_cast<std::ptrdiff_t>(i));
      return true;
    }
  }
  return false;
}

const Animal* AnimalSystem::find(EntityId id) const noexcept {
  for (const Animal& animal : animals_) {
    if (animal.id == id) {
      return &animal;
    }
  }
  return nullptr;
}

Animal* AnimalSystem::find(EntityId id) noexcept {
  for (Animal& animal : animals_) {
    if (animal.id == id) {
      return &animal;
    }
  }
  return nullptr;
}

bool AnimalSystem::feed(EntityId id, float amount) {
  if (!(amount > 0.0f)) {
    return false;
  }
  Animal* animal = find(id);
  if (animal == nullptr) {
    return false;
  }

  animal->hunger01 = clamp01(animal->hunger01 - amount * params_.feed_hunger_reduction);
  animal->tameness01 = clamp01(animal->tameness01 + amount * params_.feed_tameness_gain);
  if (animal->tameness01 >= params_.tame_threshold) {
    animal->tame = true;
  }
  return true;
}

bool in_pen(Vec3i pos, const AnimalPen& pen) noexcept {
  return pen.contains(pos);
}

bool AnimalSystem::graze(EntityId id, float pasture01) {
  Animal* animal = find(id);
  if (animal == nullptr || !is_grazer(*animal)) {
    return false;
  }
  // M44-ANIMALS-06: graze только назначает пастбище. Голод не трогаем — его
  // снимает tick_day один раз за день.
  animal->pasture01 = clamp01(pasture01);
  return true;
}

bool AnimalSystem::graze(EntityId id, float pasture01, const AnimalPen& pen) {
  Animal* animal = find(id);
  if (animal == nullptr) {
    return false;
  }
  if (!is_grazer(*animal)) {
    animal->pasture01 = 0.0f;
    return false;
  }
  if (!pen.contains(animal->pos)) {
    // M44-ANIMALS-06 (rev M44-ANIMALS-06-review): отказ загона должен
    // ОТОЗВАТЬ уже назначенное пастбище, иначе скот, вынесенный из загона,
    // продолжал бы кормиться в tick_day.
    animal->pasture01 = 0.0f;
    return false;
  }
  animal->pasture01 = clamp01(pasture01);
  return true;
}

std::uint32_t AnimalSystem::graze_all(float pasture01) {
  const float pasture = clamp01(pasture01);

  std::uint32_t grazed = 0;
  for (Animal& animal : animals_) {
    if (!is_grazer(animal)) {
      continue;
    }
    animal.pasture01 = pasture;
    ++grazed;
  }
  return grazed;
}

std::uint32_t AnimalSystem::graze_all(float pasture01, const AnimalPen& pen) {
  const float pasture = clamp01(pasture01);

  std::uint32_t grazed = 0;
  for (Animal& animal : animals_) {
    if (!is_grazer(animal)) {
      continue;
    }
    if (!pen.contains(animal.pos)) {
      // Скот вне загона теряет пастбище (rev): иначе вышедшее стадо
      // продолжало бы пастись по старому pasture01.
      animal.pasture01 = 0.0f;
      continue;
    }
    animal.pasture01 = pasture;
    ++grazed;
  }
  return grazed;
}

AnimalDayResult AnimalSystem::tick_day(float days) {
  AnimalDayResult result;
  if (!(days > 0.0f)) {
    return result;
  }

  const float hunger_gain = params_.hunger_per_day * days;
  const float graze_loss = params_.graze_hunger_per_day * days;
  const float health_loss = params_.health_loss_hungry * days;
  const std::uint32_t units = whole_units_for_days(days);

  for (Animal& animal : animals_) {
    // Выпас и голод считаются одной суммой за день (M44-ANIMALS-06): сначала
    // «съедаем» graze_hunger_per_day * pasture01, потом прибавляем дневной
    // голод, и только затем зажимаем. Раздельные зажимы (сначала потеря, потом
    // прирост) на нижней границе «съедали» бы выпас и скот на полном пастбище
    // всё равно голодал бы, хотя graze_hunger_per_day >= hunger_per_day.
    float hunger = animal.hunger01 + hunger_gain;
    if (animal.pasture01 > 0.0f && is_grazer(animal)) {
      hunger -= graze_loss * animal.pasture01;
    }
    animal.hunger01 = clamp01(hunger);
    if (animal.hunger01 >= kAnimalStarvingHunger01) {
      animal.health01 = clamp01(animal.health01 - health_loss);
    }
    animal.breed_cooldown_days = sanitize_nonnegative(animal.breed_cooldown_days - days);

    // Продукция по виду и состоянию после обновления: сытая и здоровая коза
    // даёт молоко, курица — яйца. Собаки/волки не дают ничего.
    if (units > 0 && animal.health01 > kAnimalProduceHealth01 &&
        animal.hunger01 < kAnimalProduceHunger01) {
      if (animal.kind == AnimalKind::Goat) {
        saturating_add(result.milk, units);
      } else if (animal.kind == AnimalKind::Chicken) {
        saturating_add(result.eggs, units);
      }
    }
  }

  // Уплотнение на месте: погибшие (health01 <= 0) удаляются без аллокаций,
  // порядок выживших сохраняется.
  std::size_t kept = 0;
  for (std::size_t i = 0; i < animals_.size(); ++i) {
    if (animals_[i].health01 > 0.0f) {
      if (kept != i) {
        animals_[kept] = animals_[i];
      }
      ++kept;
    }
  }
  if (kept < animals_.size()) {
    animals_.resize(kept);
  }
  return result;
}

bool AnimalSystem::breed(EntityId a, EntityId b, EntityId child_id) {
  if (a == kNoEntity || b == kNoEntity || child_id == kNoEntity || a == b) {
    return false;
  }
  if (animals_.size() >= params_.max_animals) {
    return false;
  }
  if (find(child_id) != nullptr) {
    return false;
  }

  const Animal* parent_a = find(a);
  const Animal* parent_b = find(b);
  if (parent_a == nullptr || parent_b == nullptr) {
    return false;
  }
  if (!parent_a->tame || !parent_b->tame) {
    return false;
  }
  if (parent_a->kind != parent_b->kind || parent_a->kind == AnimalKind::Wolf) {
    return false;
  }
  if (parent_a->hunger01 > params_.breed_hunger_max ||
      parent_b->hunger01 > params_.breed_hunger_max) {
    return false;
  }
  if (parent_a->breed_cooldown_days > 0.0f || parent_b->breed_cooldown_days > 0.0f) {
    return false;
  }

  Animal child;
  child.id = child_id;
  child.kind = parent_a->kind;
  child.role = child.kind == AnimalKind::Dog ? AnimalRole::Guard : AnimalRole::Livestock;
  child.tameness01 = kAnimalChildTameness01;
  child.pos = parent_a->pos;
  if (!add(child)) {
    return false;
  }

  // add() мог перевыделить вектор: родителей ищем заново, указатели выше уже
  // не используем.
  Animal* bred_a = find(a);
  Animal* bred_b = find(b);
  if (bred_a != nullptr) {
    bred_a->breed_cooldown_days = params_.breed_cooldown_days;
  }
  if (bred_b != nullptr) {
    bred_b->breed_cooldown_days = params_.breed_cooldown_days;
  }
  return true;
}

bool AnimalSystem::is_guard(EntityId id) const noexcept {
  const Animal* animal = find(id);
  return animal != nullptr && animal->role == AnimalRole::Guard && animal->tame &&
         animal->guarding && animal->health01 > 0.0f;
}

EntityId AnimalSystem::guard_alert(EntityId guard,
                                   std::span<const Animal> predators) const noexcept {
  const Animal* self = find(guard);
  if (self == nullptr || self->role != AnimalRole::Guard || !self->tame || !self->guarding ||
      self->health01 <= 0.0f) {
    return kNoEntity;
  }

  const double radius = static_cast<double>(params_.guard_radius);
  if (!(radius > 0.0)) {
    return kNoEntity;
  }
  const double max_distance_sq = radius * radius;

  EntityId best = kNoEntity;
  double best_distance_sq = 0.0;
  for (const Animal& predator : predators) {
    if (predator.id == kNoEntity || predator.id == guard || predator.health01 <= 0.0f) {
      continue;
    }

    const double dx = static_cast<double>(predator.pos.x) - static_cast<double>(self->pos.x);
    const double dy = static_cast<double>(predator.pos.y) - static_cast<double>(self->pos.y);
    const double dz = static_cast<double>(predator.pos.z) - static_cast<double>(self->pos.z);
    const double distance_sq = dx * dx + dy * dy + dz * dz;
    if (distance_sq > max_distance_sq) {
      continue;
    }

    if (best == kNoEntity || distance_sq < best_distance_sq ||
        (distance_sq == best_distance_sq && animal_raw_id(predator.id) < animal_raw_id(best))) {
      best = predator.id;
      best_distance_sq = distance_sq;
    }
  }
  return best;
}

std::size_t AnimalSystem::memory_bytes() const noexcept {
  return animals_.capacity() * sizeof(Animal);
}

} // namespace nd
