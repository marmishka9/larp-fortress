// src/sim/animals/animals.cpp — животные: приручение, голод и охрана
// (M31-ANIMALS-01).
//
// Зона: src/sim/animals/** (AGENTS.md §2). Контракты: contracts/core.hpp
// (EntityId, Vec3i). Ни RNG, ни скрытого/глобального состояния: при одинаковой
// истории вызовов результат побайтово одинаков. tick_day проходит вектор один
// раз и уплотняет его на месте (erase без выделения памяти), поэтому 1000
// животных укладываются в бюджет < 2 мс Debug.

#include "animals.hpp"

#include <cstddef>
#include <cstdint>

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
  params.health_loss_hungry = sanitize_nonnegative(params.health_loss_hungry);
  params.feed_tameness_gain = sanitize_nonnegative(params.feed_tameness_gain);
  params.feed_hunger_reduction = sanitize_nonnegative(params.feed_hunger_reduction);
  params.tame_threshold = sanitize_tame_threshold(params.tame_threshold);
  params.guard_radius = sanitize_nonnegative(params.guard_radius);
  return params;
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

void AnimalSystem::tick_day(float days) {
  if (!(days > 0.0f)) {
    return;
  }

  const float hunger_gain = params_.hunger_per_day * days;
  const float health_loss = params_.health_loss_hungry * days;

  for (Animal& animal : animals_) {
    animal.hunger01 = clamp01(animal.hunger01 + hunger_gain);
    if (animal.hunger01 >= kAnimalStarvingHunger01) {
      animal.health01 = clamp01(animal.health01 - health_loss);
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
