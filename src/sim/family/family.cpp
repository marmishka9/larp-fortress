// src/sim/family/family.cpp — реализация M5-FAMILY-01.
//
// Зона: src/sim/family/**, тесты — tests/sim/family/**. Контракты не меняются.
// Подробная модель, правила детерминизма и бюджет — в family.hpp.

#include "family.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace nd {
namespace {

constexpr bool valid_entity(EntityId id) noexcept {
  return id != kNoEntity;
}

FamilyTuning sanitize(FamilyTuning tuning) noexcept {
  if (tuning.pair_opinion < -100) {
    tuning.pair_opinion = -100;
  }
  if (tuning.pair_opinion > 100) {
    tuning.pair_opinion = 100;
  }
  // NaN не проходит первую проверку и превращается в 0 («зачатий нет»).
  if (!(tuning.daily_pregnancy_chance >= 0.0f)) {
    tuning.daily_pregnancy_chance = 0.0f;
  }
  if (tuning.daily_pregnancy_chance > 1.0f) {
    tuning.daily_pregnancy_chance = 1.0f;
  }
  if (tuning.gestation_days == 0) {
    tuning.gestation_days = 1;
  }
  if (tuning.adult_age_days == 0) {
    tuning.adult_age_days = 1;
  }
  if (tuning.child_growth_days == 0) {
    tuning.child_growth_days = 1;
  }
  // tuning.max_children беззнаковый: отрицательным стать не может, 0 —
  // валидный «детей больше не будет», поэтому дополнительная санитизация не
  // нужна (M32-FAM-04).
  return tuning;
}

// Фокусный навык ребёнка выбирается из сырого id детерминированно: никакого
// Rng, никакой зависимости от порядка добавления.
Skill child_focus(EntityId id) noexcept {
  constexpr std::uint32_t kSkills = static_cast<std::uint32_t>(kSkillCount);
  const std::uint32_t index = family_raw_id(id) % kSkills;
  return static_cast<Skill>(1 + index); // валидные SkillId: 1..kSkillCount
}

bool same_raw(EntityId a, EntityId b) noexcept {
  return family_raw_id(a) == family_raw_id(b);
}

bool raw_less(EntityId a, EntityId b) noexcept {
  return family_raw_id(a) < family_raw_id(b);
}

bool ids_contain(const std::vector<EntityId>& ids, EntityId id) noexcept {
  const auto slot = std::lower_bound(ids.begin(), ids.end(), id, raw_less);
  return slot != ids.end() && *slot == id;
}

void ids_insert(std::vector<EntityId>& ids, EntityId id) {
  ids.insert(std::lower_bound(ids.begin(), ids.end(), id, raw_less), id);
}

void ids_erase(std::vector<EntityId>& ids, EntityId id) noexcept {
  const auto slot = std::lower_bound(ids.begin(), ids.end(), id, raw_less);
  if (slot != ids.end() && *slot == id) {
    ids.erase(slot);
  }
}

} // namespace

float family_growth_for_age(std::uint32_t age_days, std::uint32_t growth_days) noexcept {
  if (growth_days == 0) {
    growth_days = 1;
  }
  const float growth = static_cast<float>(age_days) / static_cast<float>(growth_days);
  return growth >= 1.0f ? 1.0f : growth;
}

void apply_family_grief(Mood& mood, std::int16_t mood_delta, std::int16_t stress_delta) noexcept {
  int mood_value = static_cast<int>(mood.mood) + static_cast<int>(mood_delta);
  if (mood_value < -100) {
    mood_value = -100;
  }
  if (mood_value > 100) {
    mood_value = 100;
  }

  int stress_value = static_cast<int>(mood.stress) + static_cast<int>(stress_delta);
  if (stress_value < 0) {
    stress_value = 0;
  }
  if (stress_value > 100) {
    stress_value = 100;
  }

  mood.mood = static_cast<std::int16_t>(mood_value);
  mood.stress = static_cast<std::int16_t>(stress_value);
}

FamilySystem::FamilySystem(FamilyTuning tuning) noexcept : tuning_(sanitize(tuning)) {}

void FamilySystem::set_tuning(FamilyTuning tuning) noexcept {
  tuning_ = sanitize(tuning);
}

// --- регистрация ----------------------------------------------------------

bool FamilySystem::add_marriage(EntityId a, EntityId b, Tick tick) {
  if (!valid_entity(a) || !valid_entity(b) || a == b) {
    return false;
  }
  if (is_married(a) || is_married(b) || is_child(a) || is_child(b)) {
    return false;
  }
  if (!raw_less(a, b)) {
    std::swap(a, b);
  }

  Marriage marriage;
  marriage.a = a;
  marriage.b = b;
  marriage.married_tick = tick;
  marriages_.push_back(marriage);
  ids_insert(married_members_, a);
  ids_insert(married_members_, b);
  return true;
}

Child* FamilySystem::add_child(EntityId id, EntityId mother, EntityId father,
                               std::uint32_t age_days) {
  // Дедупликация по всем записям, а не по is_child(): взрослый ребёнок уже не
  // считается ребёнком, но вторую запись с тем же id создавать нельзя.
  if (!valid_entity(id) || ids_contain(child_ids_, id)) {
    return nullptr;
  }

  Child child;
  child.id = id;
  child.mother = mother;
  child.father = father;
  child.age_days = age_days;
  child.growth = family_growth_for_age(age_days, tuning_.child_growth_days);
  child.adult = age_days >= tuning_.adult_age_days;
  child.focus = child_focus(id);
  children_.push_back(child);
  ids_insert(child_ids_, id);
  if (child.adult) {
    ids_insert(adult_ids_, id);
  }
  // Ёмкость adult_ids_ держим не меньше числа детей: взросление в tick_day
  // (ids_insert) тогда не аллоцирует и не нарушает бюджет горячего пути.
  adult_ids_.reserve(children_.capacity());
  return &children_.back();
}

// --- восстановление из сейва ----------------------------------------------

bool FamilySystem::restore_marriage(const Marriage& marriage) {
  const EntityId a = marriage.a;
  const EntityId b = marriage.b;
  if (!valid_entity(a) || !valid_entity(b) || a == b) {
    return false;
  }
  if (is_married(a) || is_married(b) || is_child(a) || is_child(b)) {
    return false;
  }
  // Беременность без носителя или носитель вне пары — битый сейв.
  if (marriage.expectant != kNoEntity && marriage.expectant != a && marriage.expectant != b) {
    return false;
  }
  if (marriage.expectant == kNoEntity && marriage.pregnancy_days != 0) {
    return false;
  }

  Marriage restored = marriage;
  // Нормализация как в add_marriage: a — меньший сырой id. expectant хранит
  // идентичность жителя, поэтому перестановка полей его не затрагивает.
  if (!raw_less(a, b)) {
    restored.a = b;
    restored.b = a;
  }
  marriages_.push_back(restored);
  ids_insert(married_members_, restored.a);
  ids_insert(married_members_, restored.b);
  return true;
}

bool FamilySystem::set_marriage_state(EntityId a, EntityId b, std::uint32_t days_married,
                                      Tick married_tick, EntityId expectant,
                                      std::uint32_t pregnancy_days) {
  if (!valid_entity(a) || !valid_entity(b) || a == b) {
    return false;
  }
  if (expectant != kNoEntity && expectant != a && expectant != b) {
    return false;
  }
  if (expectant == kNoEntity && pregnancy_days != 0) {
    return false;
  }

  for (Marriage& marriage : marriages_) {
    const bool same_pair =
        (marriage.a == a && marriage.b == b) || (marriage.a == b && marriage.b == a);
    if (!same_pair) {
      continue;
    }
    marriage.married_tick = married_tick;
    marriage.days_married = days_married;
    marriage.expectant = expectant;
    marriage.pregnancy_days = pregnancy_days;
    return true;
  }
  return false;
}

Child* FamilySystem::restore_child(const Child& child) {
  if (!valid_entity(child.id) || ids_contain(child_ids_, child.id)) {
    return nullptr;
  }

  Child restored = child;
  // growth и adult — производные от возраста, а не поля сейва: битый или
  // устаревший файл не может сделать «взрослым» несовершеннолетнего и наоборот
  // (M33-FAM-05). Взросление в tick_day() замораживает age_days, поэтому у
  // легально выросшего ребёнка условие всегда выполняется.
  restored.growth = family_growth_for_age(restored.age_days, tuning_.child_growth_days);
  restored.adult = restored.age_days >= tuning_.adult_age_days;
  children_.push_back(restored);
  ids_insert(child_ids_, restored.id);
  if (restored.adult) {
    ids_insert(adult_ids_, restored.id);
  }
  adult_ids_.reserve(children_.capacity());
  return &children_.back();
}

// --- отношения ------------------------------------------------------------

std::size_t FamilySystem::form_pairs(const RelationshipGraph& graph,
                                     const std::vector<EntityId>& residents, Tick tick,
                                     std::vector<FamilyEvent>* events) {
  if (events != nullptr) {
    events->clear();
  }

  // Кандидаты: живые, не дети и не в браке, без дубликатов, по возрастанию
  // сырого id. Порядок входа на результат не влияет.
  std::vector<EntityId> candidates;
  candidates.reserve(residents.size());
  for (const EntityId id : residents) {
    if (!valid_entity(id) || is_child(id) || is_married(id)) {
      continue;
    }
    candidates.push_back(id);
  }
  std::sort(candidates.begin(), candidates.end(), raw_less);
  candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());

  const std::size_t count = candidates.size();
  std::vector<char> taken(count, 0);
  std::vector<Relationship> edges;
  edges.reserve(RelationshipGraph::kMaxEdgesPerEntity);

  std::size_t formed = 0;
  for (std::size_t i = 0; i < count; ++i) {
    if (taken[i] != 0) {
      continue;
    }
    const EntityId a = candidates[i];

    // graph.top() отдаёт рёбра a -> b по убыванию opinion; взаимность
    // проверяется обратным ребром, иначе пара не образуется.
    edges.clear();
    graph.top(a, RelationshipGraph::kMaxEdgesPerEntity, edges);

    EntityId best = kNoEntity;
    std::size_t best_slot = 0;
    int best_key = 0;
    for (const Relationship& edge : edges) {
      const EntityId b = edge.other;
      if (!valid_entity(b) || same_raw(a, b)) {
        continue;
      }
      const auto slot = std::lower_bound(candidates.begin(), candidates.end(), b, raw_less);
      if (slot == candidates.end() || !same_raw(*slot, b)) {
        continue; // не житель колонии (или ребёнок/женатый, их нет в списке)
      }
      const std::size_t j = static_cast<std::size_t>(slot - candidates.begin());
      if (taken[j] != 0) {
        continue;
      }
      if (edge.opinion < tuning_.pair_opinion) {
        continue;
      }
      const int opinion_back = graph.opinion(b, a);
      if (opinion_back < tuning_.pair_opinion) {
        continue;
      }

      const int key = std::min(static_cast<int>(edge.opinion), opinion_back);
      if (best == kNoEntity || key > best_key ||
          (key == best_key && family_raw_id(b) < family_raw_id(best))) {
        best = b;
        best_slot = j;
        best_key = key;
      }
    }

    if (best != kNoEntity && add_marriage(a, best, tick)) {
      taken[i] = 1;
      taken[best_slot] = 1;
      ++formed;
      if (events != nullptr) {
        events->push_back(FamilyEvent{FamilyEventKind::PairFormed, a, best, kNoEntity, tick, 0});
      }
    }
  }
  return formed;
}

// --- игровой день ---------------------------------------------------------

FamilyDayResult FamilySystem::tick_day(Rng& rng, const FamilyChildSpawner& spawner, Tick tick,
                                       std::vector<FamilyEvent>* events) {
  if (events != nullptr) {
    events->clear();
  }
  FamilyDayResult result;

  // 1) Дети: возраст, рост, обучение. Новорождённый получает age_days == 0,
  // потому что роды идут после этого цикла (см. шаг 2). Взрослые (adult) уже
  // не растут и не учатся: их возраст/навыки — замороженная история семьи.
  for (Child& child : children_) {
    if (child.adult) {
      continue;
    }

    ++child.age_days;
    child.growth = family_growth_for_age(child.age_days, tuning_.child_growth_days);

    if (child.age_days < tuning_.adult_age_days && tuning_.child_xp_per_day > 0) {
      child.skills.gain_xp(child.focus, tuning_.child_xp_per_day);
    }

    if (child.age_days >= tuning_.adult_age_days) {
      // Взросление ровно один раз: adult=true выключает рост навсегда и не даёт
      // повторно эмитить Adulthood. Индекс взрослых пополняется без аллокаций
      // (ёмкость зарезервирована при регистрации ребёнка).
      child.adult = true;
      ids_insert(adult_ids_, child.id);
      ++result.adults;
      if (events != nullptr) {
        events->push_back(FamilyEvent{FamilyEventKind::Adulthood, kNoEntity, kNoEntity, child.id,
                                      tick, child.age_days});
      }
    }
    ++result.children;
  }

  // 2) Пары: день свадьбы, беременность или один бросок Rng на зачатие.
  // Итерация по marriages_ фиксирована порядком регистрации браков.
  for (Marriage& marriage : marriages_) {
    ++marriage.days_married;

    if (marriage.pregnant()) {
      ++marriage.pregnancy_days;
      if (marriage.pregnancy_days < tuning_.gestation_days) {
        continue;
      }

      // На лимите записей детей роды не регистрируются: spawner не вызывается
      // (не плодим ECS-сущность), беременность просто завершается. Решение не
      // зависит от Rng, поэтому поток бросков не сдвигается.
      const bool at_capacity = children_.size() >= tuning_.max_children;
      const EntityId child_id = at_capacity || !spawner.valid()
                                    ? kNoEntity
                                    : spawner.fn(spawner.user, marriage.a, marriage.b);
      if (valid_entity(child_id) && add_child(child_id, marriage.a, marriage.b, 0) != nullptr) {
        ++result.births;
        if (events != nullptr) {
          events->push_back(
              FamilyEvent{FamilyEventKind::Birth, marriage.a, marriage.b, child_id, tick, 0});
        }
      }
      // Роды состоялись (или spawner не дал сущность, или лимит): беременность
      // кончилась.
      marriage.expectant = kNoEntity;
      marriage.pregnancy_days = 0;
      continue;
    }

    // Бросок выполняется всегда, когда вероятность > 0, даже на лимите: так
    // Rng-поток совпадает с поведением до появления max_children (без сдвига),
    // а ограничивается только регистрация зачатия.
    const bool rolled =
        tuning_.daily_pregnancy_chance > 0.0f && rng.next_float() < tuning_.daily_pregnancy_chance;
    if (rolled && children_.size() < tuning_.max_children) {
      marriage.expectant = marriage.a; // v0.1: вынашивает партнёр с меньшим raw id
      marriage.pregnancy_days = 0;
      ++result.conceptions;
      if (events != nullptr) {
        events->push_back(
            FamilyEvent{FamilyEventKind::Pregnancy, marriage.a, marriage.b, kNoEntity, tick, 0});
      }
    }
  }

  return result;
}

// --- смерть ---------------------------------------------------------------

FamilyDeath FamilySystem::on_death(EntityId dead) {
  FamilyDeath outcome;
  outcome.dead = dead;
  if (!valid_entity(dead)) {
    return outcome;
  }

  // 1) Брак распускается; порядок оставшихся браков сохраняется.
  for (std::size_t i = 0; i < marriages_.size(); ++i) {
    const Marriage& marriage = marriages_[i];
    if (marriage.a != dead && marriage.b != dead) {
      continue;
    }
    outcome.had_spouse = true;
    outcome.spouse = marriage.a == dead ? marriage.b : marriage.a;
    const EntityId member_a = marriage.a;
    const EntityId member_b = marriage.b;
    marriages_.erase(marriages_.begin() + static_cast<std::ptrdiff_t>(i));
    ids_erase(married_members_, member_a);
    ids_erase(married_members_, member_b);
    break;
  }

  // 2) Дети теряют родителя: флаг ставится один раз, новый осиротевший
  // ребёнок считается ровно в день смерти родителя.
  std::uint32_t affected = 0;
  for (Child& child : children_) {
    if (child.mother == dead) {
      if (!child.mother_dead) {
        child.mother_dead = true;
        ++affected;
      }
    } else if (child.father == dead) {
      if (!child.father_dead) {
        child.father_dead = true;
        ++affected;
      }
    }
  }
  outcome.orphaned_children = affected;

  if (outcome.had_spouse) {
    outcome.spouse_mood_delta = kFamilySpouseDeathMood;
    outcome.spouse_stress_delta = kFamilySpouseDeathStress;
  }
  if (affected > 0) {
    outcome.child_mood_delta = kFamilyParentDeathMood;
    outcome.child_stress_delta = kFamilyParentDeathStress;
  }

  // 3) Запись умершего ребёнка удаляется: семья помнит флаги родителей, но не
  // держит мёртвого в списке растущих детей. Оба индекса — отдельные
  // отсортированные векторы, поэтому скан детей остаётся холодным.
  ids_erase(child_ids_, dead);
  ids_erase(adult_ids_, dead);
  for (std::size_t i = 0; i < children_.size(); ++i) {
    if (children_[i].id != dead) {
      continue;
    }
    children_.erase(children_.begin() + static_cast<std::ptrdiff_t>(i));
    break;
  }

  return outcome;
}

// --- чтение ---------------------------------------------------------------

const Marriage* FamilySystem::find_marriage(EntityId member) const noexcept {
  if (!valid_entity(member) || !ids_contain(married_members_, member)) {
    return nullptr;
  }
  for (const Marriage& marriage : marriages_) {
    if (marriage.a == member || marriage.b == member) {
      return &marriage;
    }
  }
  return nullptr;
}

bool FamilySystem::is_married(EntityId member) const noexcept {
  return valid_entity(member) && ids_contain(married_members_, member);
}

bool FamilySystem::is_child(EntityId id) const noexcept {
  // Запись ребёнка минус разреженный индекс взрослых: взрослый остаётся в
  // child_ids_ (история, find_child), но is_child() для него false.
  return valid_entity(id) && ids_contain(child_ids_, id) && !ids_contain(adult_ids_, id);
}

const Child* FamilySystem::find_child(EntityId id) const noexcept {
  if (!valid_entity(id) || !ids_contain(child_ids_, id)) {
    return nullptr;
  }
  for (const Child& child : children_) {
    if (child.id == id) {
      return &child;
    }
  }
  return nullptr;
}

std::size_t FamilySystem::orphan_count() const noexcept {
  std::size_t orphans = 0;
  for (const Child& child : children_) {
    if (child.mother_dead || child.father_dead) {
      ++orphans;
    }
  }
  return orphans;
}

void FamilySystem::clear() noexcept {
  marriages_.clear();
  children_.clear();
  married_members_.clear();
  child_ids_.clear();
  adult_ids_.clear();
}

std::size_t FamilySystem::memory_bytes() const noexcept {
  return marriages_.capacity() * sizeof(Marriage) + children_.capacity() * sizeof(Child) +
         (married_members_.capacity() + child_ids_.capacity() + adult_ids_.capacity()) *
             sizeof(EntityId);
}

} // namespace nd
