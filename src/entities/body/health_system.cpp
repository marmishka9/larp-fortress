#include "health_system.hpp"

#include <algorithm>

namespace nd::body {
namespace {

float clamp01(float value) noexcept {
  if (!(value > 0.0f)) { // отсекает и NaN
    return 0.0f;
  }
  return value > 1.0f ? 1.0f : value;
}

std::uint32_t function_bit(BodyFunction function) noexcept {
  return static_cast<std::uint32_t>(function);
}

// Суммарная толщина слоёв [0, layer] в метрах.
float layer_top(const BodyPart& part, std::uint8_t layer) noexcept {
  float top = 0.0f;
  for (std::size_t i = 0; i <= layer && i < part.tissue_count; ++i) {
    top += part.tissues[i].thickness_m;
  }
  return top;
}

// Самый глубокий слой, которого достигает `depth` метров от поверхности.
std::uint8_t reached_layer(const BodyPart& part, float depth) noexcept {
  if (part.tissue_count == 0 || !(depth > 0.0f)) {
    return kNoTissueLayer;
  }
  std::uint8_t reached = 0;
  float top = 0.0f;
  for (std::size_t i = 0; i < part.tissue_count; ++i) {
    top += part.tissues[i].thickness_m;
    if (depth >= top) {
      reached = static_cast<std::uint8_t>(i);
    } else {
      break;
    }
  }
  return reached;
}

float bleeding_coefficient(WoundType type) noexcept {
  switch (type) {
  case WoundType::Blunt:
    return 0.05f;
  case WoundType::Cut:
    return 1.0f;
  case WoundType::Stab:
    return 0.8f;
  case WoundType::Gunshot:
    return 1.6f;
  case WoundType::Burn:
    return 0.1f;
  case WoundType::Frostbite:
    return 0.0f;
  case WoundType::Crush:
    return 0.2f;
  case WoundType::Explosive:
    return 1.4f;
  case WoundType::Bite:
    return 0.6f;
  case WoundType::Acid:
    return 0.15f;
  case WoundType::Count:
    break;
  }
  return 0.0f;
}

float pain_coefficient(WoundType type) noexcept {
  switch (type) {
  case WoundType::Blunt:
    return 0.5f;
  case WoundType::Cut:
    return 0.8f;
  case WoundType::Stab:
    return 0.7f;
  case WoundType::Gunshot:
    return 1.0f;
  case WoundType::Burn:
    return 1.0f;
  case WoundType::Frostbite:
    return 0.6f;
  case WoundType::Crush:
    return 1.0f;
  case WoundType::Explosive:
    return 1.0f;
  case WoundType::Bite:
    return 0.8f;
  case WoundType::Acid:
    return 0.9f;
  case WoundType::Count:
    break;
  }
  return 0.0f;
}

float infection_coefficient(WoundType type) noexcept {
  switch (type) {
  case WoundType::Cut:
    return 0.05f;
  case WoundType::Stab:
    return 0.08f;
  case WoundType::Gunshot:
    return 0.1f;
  case WoundType::Crush:
    return 0.12f;
  case WoundType::Bite:
    return 0.3f;
  case WoundType::Acid:
    return 0.25f;
  case WoundType::Burn:
    return 0.1f;
  case WoundType::Blunt:
  case WoundType::Frostbite:
  case WoundType::Explosive:
  case WoundType::Count:
    break;
  }
  return 0.0f;
}

float nerve_coefficient(WoundType type) noexcept {
  switch (type) {
  case WoundType::Blunt:
    return 0.2f;
  case WoundType::Cut:
    return 0.3f;
  case WoundType::Stab:
    return 0.35f;
  case WoundType::Gunshot:
    return 0.5f;
  case WoundType::Burn:
    return 0.3f;
  case WoundType::Frostbite:
    return 0.2f;
  case WoundType::Crush:
    return 0.3f;
  case WoundType::Explosive:
    return 0.5f;
  case WoundType::Bite:
    return 0.3f;
  case WoundType::Acid:
    return 0.2f;
  case WoundType::Count:
    break;
  }
  return 0.0f;
}

bool severable(WoundType type) noexcept {
  switch (type) {
  case WoundType::Cut:
  case WoundType::Crush:
  case WoundType::Explosive:
  case WoundType::Gunshot:
  case WoundType::Bite:
    return true;
  case WoundType::Blunt:
  case WoundType::Stab: // колотая рана не отрывает часть целиком
  case WoundType::Burn:
  case WoundType::Frostbite:
  case WoundType::Acid:
  case WoundType::Count:
    break;
  }
  return false;
}

bool arterial_capable(WoundType type) noexcept {
  switch (type) {
  case WoundType::Cut:
  case WoundType::Stab:
  case WoundType::Gunshot:
  case WoundType::Explosive:
  case WoundType::Bite:
    return true;
  case WoundType::Blunt:
  case WoundType::Burn:
  case WoundType::Frostbite:
  case WoundType::Crush:
  case WoundType::Acid:
  case WoundType::Count:
    break;
  }
  return false;
}

void merge_wound(Wound& target, const Wound& incoming) noexcept {
  target.bleeding = clamp01(target.bleeding + incoming.bleeding);
  target.pain = std::max(target.pain, incoming.pain);
  target.infection = std::max(target.infection, incoming.infection);
  target.depth = std::max(target.depth, incoming.depth);
  target.size = std::max(target.size, incoming.size);
  target.nerve_damage = std::max(target.nerve_damage, incoming.nerve_damage);
  target.severed = target.severed || incoming.severed;
  target.arterial = target.arterial || incoming.arterial;
  target.type = incoming.type;
  target.part = incoming.part;
  target.tissue_layer = incoming.tissue_layer;
  target.created_tick = incoming.created_tick;
}

// --- Снимки геометрии ран (M43-BODY-01) -----------------------------------

// Ключ снимка — поля раны, которые не меняет лечение (medical правит только
// depth/size/bleeding/pain/infection/arterial). Позиция в health.wounds
// ключом не является: внешний push/erase/resize не должен ронять чужие
// снимки.
bool origin_matches_wound(const WoundOrigin& origin, const Wound& wound) noexcept {
  return origin.captured && origin.created_tick == wound.created_tick &&
         origin.part == wound.part && origin.type == wound.type && origin.severed == wound.severed;
}

void capture_origin(WoundOrigin& origin, const Wound& wound) noexcept {
  origin.depth = wound.depth;
  origin.size = wound.size;
  origin.tissue_layer = wound.tissue_layer;
  origin.created_tick = wound.created_tick;
  origin.part = wound.part;
  origin.type = wound.type;
  origin.severed = wound.severed;
  origin.captured = true;
  origin.match_index = kInvalidWoundIndex;
}

// Снимок слитой раны: геометрия — максимум из прежней (на момент ранения) и
// текущего слота, ключ — по слитой ране (merge_wound берёт поля входящей).
void merge_origin(WoundOrigin& origin, const Wound& wound) noexcept {
  if (!origin.captured) {
    capture_origin(origin, wound);
    return;
  }
  origin.depth = std::max(origin.depth, wound.depth);
  origin.size = std::max(origin.size, wound.size);
  if (wound.tissue_layer != kNoTissueLayer &&
      (origin.tissue_layer == kNoTissueLayer || wound.tissue_layer > origin.tissue_layer)) {
    origin.tissue_layer = wound.tissue_layer;
  }
  origin.created_tick = wound.created_tick;
  origin.part = wound.part;
  origin.type = wound.type;
  origin.severed = wound.severed;
  origin.match_index = kInvalidWoundIndex;
}

} // namespace

DamageOutcome HealthSystem::apply_damage(Body& body, Health& health, const DamageEvent& event,
                                         Tick tick) const {
  DamageOutcome out;

  BodyPart* part = find_part(body, event.part);
  if (part == nullptr) {
    out.reject = DamageReject::NoPart;
    return out;
  }
  if (event.tissue_layer != kNoTissueLayer && !tissue_layer_valid(*part, event.tissue_layer)) {
    out.reject = DamageReject::BadLayer;
    return out;
  }
  if (part_detached(body, health, part->id)) {
    out.reject = DamageReject::DetachedPart;
    return out;
  }

  const float part_size = part->size > 0.0f ? part->size : 1.0f;
  const float penetration = clamp01(event.penetration);
  const float energy = event.energy_j > 0.0f ? event.energy_j : 0.0f;
  const float damage = clamp01(energy / std::max(params_.reference_energy_j, 1.0f));

  float depth = penetration * part_size;
  std::uint8_t reached = kNoTissueLayer;
  if (event.tissue_layer != kNoTissueLayer) {
    // Combat уже локализовал попадание: слой из события — самый глубокий.
    reached = event.tissue_layer;
    depth = std::max(depth, layer_top(*part, reached));
  } else {
    reached = reached_layer(*part, depth);
  }
  depth = std::min(depth, part_size);

  const bool severed =
      severable(event.type) && part->parent != 0 && penetration >= params_.sever_penetration &&
      damage >= params_.sever_energy_fraction && depth >= part_size * params_.sever_depth_fraction;

  const bool arterial = !severed && arterial_capable(event.type) && penetration >= 0.5f &&
                        damage >= 0.35f && depth >= part_size * 0.45f;

  const float severity = clamp01(damage * (0.3f + 0.7f * depth / part_size));
  float bleeding = bleeding_coefficient(event.type) * severity * params_.bleeding_scale;
  if (arterial) {
    bleeding *= params_.arterial_multiplier;
  }

  // Разрушение слоёв: внешние пробиты насквозь, целевой — на долю толщины.
  if (reached != kNoTissueLayer) {
    for (std::size_t i = 0; i <= reached && i < part->tissue_count; ++i) {
      const float breach =
          (severed || i < reached)
              ? 1.0f
              : clamp01(depth / std::max(layer_top(*part, static_cast<std::uint8_t>(i)), 1e-6f));
      const float loss = breach * (0.5f + 0.5f * damage);
      part->tissues[i].integrity = std::max(0.0f, part->tissues[i].integrity - loss);
    }
  }
  if (severed) {
    for (std::size_t i = 0; i < part->tissue_count; ++i) {
      part->tissues[i].integrity = 0.0f;
    }
  }

  Wound wound;
  wound.type = event.type;
  wound.part = event.part;
  wound.depth = depth;
  wound.size = std::min(part_size, part_size * (0.05f + 0.35f * damage));
  wound.bleeding = clamp01(bleeding);
  wound.pain = clamp01(pain_coefficient(event.type) * severity);
  wound.infection = clamp01(infection_coefficient(event.type) * severity);
  wound.created_tick = static_cast<std::uint32_t>(tick);
  wound.tissue_layer = reached;
  wound.severed = severed;
  wound.arterial = arterial;
  wound.nerve_damage = severed ? 1.0f : clamp01(nerve_coefficient(event.type) * severity);
  if (severed) {
    wound.pain = std::max(wound.pain, 0.8f);
  }

  if (health.wounds.size() < params_.max_wounds) {
    health.wounds.push_back(wound);
    out.wound_index = health.wounds.size() - 1;
  } else {
    out.wound_index = merge_slot(health);
    if (out.wound_index == kInvalidWoundIndex) {
      out.reject = DamageReject::WoundLimit;
      return out;
    }
    merge_wound(health.wounds[out.wound_index], wound);
  }

  out.applied = true;
  // Первый тик кровопотери учитывается сразу, чтобы blood менялся не только
  // после вызова tick(). При merge берём итоговое кровотечение слота.
  health.blood =
      clamp01(health.blood - health.wounds[out.wound_index].bleeding * params_.tick_seconds);
  refresh_vitals(health, params_.tick_seconds);
  out.cause = death_cause(body, health);
  out.lethal = out.cause != DeathCause::None;
  return out;
}

DamageOutcome HealthSystem::apply_damage(BodyState& state, const DamageEvent& event) const {
  if (state.dead) {
    DamageOutcome out;
    out.reject = DamageReject::DeadBody;
    return out;
  }
  // Согласуем снимки с текущими ранами ДО изменения: внешний код (medical,
  // сейв, combat) мог добавить/убрать раны в обход BodyState. Снимок без
  // своей раны отбрасывается, новая рана остаётся без снимка (fallback на
  // текущую геометрию) — чужие снимки не теряются.
  assign_origins_to_wounds(state);
  std::size_t kept = 0;
  for (std::size_t i = 0; i < state.wound_origins.size(); ++i) {
    if (state.wound_origins[i].match_index == kInvalidWoundIndex) {
      continue;
    }
    state.wound_origins[kept++] = state.wound_origins[i];
  }
  state.wound_origins.resize(kept);

  const std::size_t wounds_before = state.health.wounds.size();
  DamageOutcome out = apply_damage(state.body, state.health, event, state.tick);
  if (out.applied) {
    record_wound_origin(state, wounds_before, out.wound_index);
  }
  for (WoundOrigin& origin : state.wound_origins) {
    origin.match_index = kInvalidWoundIndex;
  }
  if (out.lethal) {
    state.dead = true;
    state.cause = out.cause;
    state.death_tick = state.tick;
  }
  return out;
}

void HealthSystem::assign_origins_to_wounds(BodyState& state) const {
  for (WoundOrigin& origin : state.wound_origins) {
    origin.match_index = kInvalidWoundIndex;
  }
  const std::vector<Wound>& wounds = state.health.wounds;
  for (std::size_t i = 0; i < wounds.size(); ++i) {
    for (WoundOrigin& origin : state.wound_origins) {
      if (origin.match_index != kInvalidWoundIndex) {
        continue;
      }
      if (!origin_matches_wound(origin, wounds[i])) {
        continue;
      }
      origin.match_index = i;
      break;
    }
  }
}

void HealthSystem::record_wound_origin(BodyState& state, std::size_t wounds_before,
                                       std::size_t wound_index) const {
  if (wound_index >= state.health.wounds.size()) {
    return;
  }
  const Wound& wound = state.health.wounds[wound_index];
  if (state.health.wounds.size() > wounds_before) {
    // apply_damage добавил рану в конец: у неё ещё нет снимка.
    WoundOrigin origin;
    capture_origin(origin, wound);
    state.wound_origins.push_back(origin);
    return;
  }
  // merge в существующий слот: снимок слота (если был) помечен match_index ==
  // wound_index до изменения. Геометрия — максимум из прежней и новой (рана
  // после merge хранит максимум, эрозия его не увеличивает), ключ — по
  // слитой ране.
  for (WoundOrigin& origin : state.wound_origins) {
    if (origin.match_index == wound_index) {
      merge_origin(origin, wound);
      return;
    }
  }
  // Снимка у слота не было (рана пришла извне/из сейва) — фиксируем текущую
  // геометрию слитой раны как исходную.
  WoundOrigin origin;
  capture_origin(origin, wound);
  state.wound_origins.push_back(origin);
}

bool HealthSystem::tick(Body& body, Health& health, float dt) const {
  advance(health, dt);
  return death_cause(body, health) == DeathCause::None;
}

bool HealthSystem::tick(BodyState& state) const {
  if (state.dead) {
    return false;
  }
  advance(state.health, params_.tick_seconds);
  ++state.tick;
  const DeathCause cause = death_cause(state.body, state.health);
  if (cause != DeathCause::None) {
    state.dead = true;
    state.cause = cause;
    state.death_tick = state.tick;
  }
  return !state.dead;
}

DeathCause HealthSystem::death_cause(const Body& body, const Health& health) const {
  if (health.blood <= params_.blood_death_threshold) {
    return DeathCause::BloodLoss;
  }
  if (health.shock >= params_.shock_death) {
    return DeathCause::Shock;
  }
  for (const BodyPart& part : body.parts) {
    if (!part.vital) {
      continue;
    }
    if (!part_destroyed(body, health, part.id, params_.vital_destroyed_integrity)) {
      continue;
    }
    if (params_.speech_marks_brain && (part.functions & function_bit(BodyFunction::Speech)) != 0) {
      return DeathCause::Brain;
    }
    return DeathCause::VitalOrgan;
  }
  return DeathCause::None;
}

std::uint32_t HealthSystem::stop_bleeding(Health& health, BodyPartId part) const {
  std::uint32_t treated = 0;
  for (Wound& wound : health.wounds) {
    if ((part == kAllBodyParts || wound.part == part) && wound.bleeding > 0.0f) {
      wound.bleeding = 0.0f;
      wound.pain = std::max(0.0f, wound.pain * 0.9f);
      ++treated;
    }
  }
  if (treated > 0) {
    // dt = 0: лечение только фиксирует кровотечение, shock/consciousness
    // доработает ближайший тик.
    refresh_vitals(health, 0.0f);
  }
  return treated;
}

std::uint32_t HealthSystem::stop_bleeding(BodyState& state, BodyPartId part) const {
  if (state.dead) {
    return 0;
  }
  return stop_bleeding(state.health, part);
}

HealOutcome HealthSystem::heal(Body& body, Health& health, std::vector<Scar>& scars,
                               BodyPartId part) const {
  return heal_impl(body, health, scars, nullptr, part);
}

HealOutcome HealthSystem::heal(BodyState& state, BodyPartId part) const {
  if (state.dead) {
    return {};
  }
  // Снимки геометрии на момент ранения: решение о шраме не должно зависеть
  // от того, что medical успел уменьшить в depth/size. Снимки сопоставляются
  // с ранами по стабильному ключу, поэтому внешний push/erase/resize
  // health.wounds не обнуляет чужие снимки; раны без снимка судятся по
  // текущей геометрии. Аллокаций нет: assign только читает, heal_impl
  // компактизирует снимки на месте.
  assign_origins_to_wounds(state);
  return heal_impl(state.body, state.health, state.scars, &state.wound_origins, part);
}

HealOutcome HealthSystem::heal_impl(Body& body, Health& health, std::vector<Scar>& scars,
                                    std::vector<WoundOrigin>* origins, BodyPartId part) const {
  HealOutcome out;
  const std::size_t count = health.wounds.size();
  // Компактизация на месте: закрытые раны выпадают, порядок остальных
  // сохраняется. Аллокаций нет — wounds уже принадлежат Health, а origins
  // (если переданы) компактизируются in-place.
  std::size_t keep = 0;
  for (std::size_t i = 0; i < count; ++i) {
    const Wound wound = health.wounds[i];
    WoundOrigin* origin = nullptr;
    if (origins != nullptr) {
      for (WoundOrigin& candidate : *origins) {
        if (candidate.match_index == i) {
          origin = &candidate;
          break;
        }
      }
    }
    const bool in_scope = part == kAllBodyParts || wound.part == part;
    // Отделённая часть не заживает: severed-рана — это отсутствие части, а не
    // открытая рана. Убирать её нельзя, иначе part_severed «пришьёт» часть.
    const bool closable = in_scope && !wound.severed && wound.bleeding <= params_.min_bleeding &&
                          wound.infection < params_.heal_max_infection;
    if (!closable) {
      if (in_scope && !wound.severed) {
        ++out.deferred;
      }
      health.wounds[keep] = wound;
      if (origin != nullptr) {
        origin->match_index = keep; // снимок переезжает вместе с раной
      }
      ++keep;
      continue;
    }

    ++out.closed;
    // Оценка шрама — по геометрии на момент ранения, если снимок есть.
    Wound judged = wound;
    if (origin != nullptr && origin->captured) {
      judged.depth = origin->depth;
      judged.size = origin->size;
      judged.tissue_layer = origin->tissue_layer;
    }
    if (origin != nullptr) {
      origin->match_index = kInvalidWoundIndex; // снимок закрытой раны не нужен
    }
    // Шрам и восстановление integrity задетых слоёв (M47-BODY-01).
    apply_wound_closure(body, health, scars, wound, judged, out);
  }
  health.wounds.resize(keep);
  if (origins != nullptr) {
    std::size_t origin_keep = 0;
    for (std::size_t i = 0; i < origins->size(); ++i) {
      if ((*origins)[i].match_index == kInvalidWoundIndex) {
        continue;
      }
      (*origins)[origin_keep++] = (*origins)[i];
    }
    origins->resize(origin_keep);
    for (WoundOrigin& origin : *origins) {
      origin.match_index = kInvalidWoundIndex;
    }
  }
  if (out.closed > 0) {
    // dt = 0: закрытие раны снимает её боль, shock/consciousness доработает
    // ближайший тик.
    refresh_vitals(health, 0.0f);
  }
  return out;
}

void HealthSystem::apply_wound_closure(Body& body, const Health& health, std::vector<Scar>& scars,
                                       const Wound& wound, const Wound& judged,
                                       HealOutcome& out) const {
  // Шрам — по `judged`: геометрия снимка на момент ранения (captured) или
  // текущая геометрия раны для старых сейвов/внешней вставки.
  if (leaves_scar(body, judged, params_.scar_rules)) {
    const float severity = scar_severity(body, judged, params_.scar_rules);
    if (severity >= params_.scar_rules.min_severity) {
      if (add_scar(scars, judged.part, severity, wound.type, judged.tissue_layer)) {
        ++out.new_scars;
      } else {
        ++out.worsened_scars;
      }
    }
  }
  // M47-BODY-01 (follow-up M43-BODY-01): заживление возвращает integrity
  // слоёв, задетых раной, иначе повторные тяжёлые раны одной части копили бы
  // урон до некроза. Уже разрушенная/отделённая часть не восстанавливается.
  restore_healed_tissues(body, health, wound.part, judged.tissue_layer);
}

void HealthSystem::restore_healed_tissues(Body& body, const Health& health, BodyPartId part_id,
                                          std::uint8_t reached_layer) const {
  const float healed = clamp01(params_.healed_layer_integrity);
  if (!(healed > 0.0f) || reached_layer == kNoTissueLayer) {
    return; // 0/NaN — восстановление отключено
  }
  if (part_detached(body, health, part_id) || part_destroyed(body, health, part_id)) {
    return; // отделённая/некротическая часть не «оживает»
  }
  BodyPart* part = find_part(body, part_id);
  if (part == nullptr || part->tissue_count == 0) {
    return;
  }
  // Как в apply_damage: слой вне живого префикса трактуется как самый
  // глубокий задетый слой части.
  const std::size_t last =
      reached_layer < part->tissue_count ? reached_layer : part->tissue_count - 1;
  for (std::size_t i = 0; i <= last; ++i) {
    if (part->tissues[i].integrity < healed) {
      part->tissues[i].integrity = healed;
    }
  }
}

bool HealthSystem::close_wound(BodyState& state, std::size_t wound_index) const {
  if (state.dead || wound_index >= state.health.wounds.size()) {
    return false;
  }
  const Wound wound = state.health.wounds[wound_index];
  // Зрелость раны: не отделена, кровь остановлена, инфекция ниже порога и
  // размер доведён медицинской эрозией до closed_wound_size_m (D-015).
  if (wound.severed || !(wound.bleeding <= params_.min_bleeding) ||
      !(wound.infection < params_.heal_max_infection) ||
      !(wound.size <= params_.closed_wound_size_m)) {
    return false;
  }

  // Снимок ищем по ключу раны (match_index транзиентен), а не по позиции:
  // внешний push/erase (medical::amputate, сейв) не сбрасывает чужие снимки.
  assign_origins_to_wounds(state);
  const WoundOrigin* origin = nullptr;
  for (const WoundOrigin& candidate : state.wound_origins) {
    if (candidate.match_index == wound_index) {
      origin = &candidate;
      break;
    }
  }
  // Геометрия для оценки шрама: снимок, если он захвачен, иначе текущая
  // геометрия раны (старые сейвы v2–v13 / внешняя вставка, captured == false).
  Wound judged = wound;
  if (origin != nullptr && origin->captured) {
    judged.depth = origin->depth;
    judged.size = origin->size;
    judged.tissue_layer = origin->tissue_layer;
  }

  // Закрываем ровно одну рану: сдвиг хвоста на месте, без аллокаций.
  state.health.wounds.erase(state.health.wounds.begin() + static_cast<std::ptrdiff_t>(wound_index));

  // Компактизация снимков: удаляется только снимок закрытой раны (и
  // осиротевшие снимки без своей раны); чужие снимки сохраняются, их
  // match_index сдвигается под новую позицию раны. Снимки без раны (внешний
  // push/amputate) трактуются как captured = false и чужие не очищают.
  std::size_t kept = 0;
  for (std::size_t i = 0; i < state.wound_origins.size(); ++i) {
    const std::size_t matched = state.wound_origins[i].match_index;
    if (matched == kInvalidWoundIndex || matched == wound_index) {
      continue;
    }
    WoundOrigin moved = state.wound_origins[i];
    moved.match_index = kInvalidWoundIndex;
    state.wound_origins[kept++] = moved;
  }
  state.wound_origins.resize(kept);

  HealOutcome out;
  apply_wound_closure(state.body, state.health, state.scars, wound, judged, out);
  // dt = 0: закрытие раны снимает её боль, shock/consciousness доработает
  // ближайший тик (как в heal_impl).
  refresh_vitals(state.health, 0.0f);
  return true;
}

void HealthSystem::advance(Health& health, float dt) const {
  if (!(dt > 0.0f)) {
    return;
  }

  float total_bleeding = 0.0f;
  for (Wound& wound : health.wounds) {
    total_bleeding += wound.bleeding;
    if (wound.bleeding > 0.0f) {
      const float keep = 1.0f - std::min(1.0f, params_.natural_clot_per_s * dt);
      wound.bleeding = std::max(0.0f, wound.bleeding * keep);
      // Асимптотическое затухание не доходит до ровного нуля; ниже порога
      // кровотечение считаем остановленным (как medical::min_bleeding), иначе
      // heal() без stop_bleeding вечно уходил бы в deferred.
      if (wound.bleeding <= params_.min_bleeding) {
        wound.bleeding = 0.0f;
      }
    }
    if (wound.infection > 0.0f && wound.infection < 1.0f) {
      wound.infection =
          clamp01(wound.infection + params_.infection_growth_per_s * dt * (1.0f + health.grime));
    }
    if (wound.pain > 0.0f) {
      const float keep = 1.0f - std::min(1.0f, params_.pain_recovery_per_s * dt);
      wound.pain = std::max(0.0f, wound.pain * keep);
    }
  }

  health.blood = clamp01(health.blood - total_bleeding * dt);
  refresh_vitals(health, dt);
}

void HealthSystem::refresh_vitals(Health& health, float dt) const {
  float pain = 0.0f;
  for (const Wound& wound : health.wounds) {
    pain += wound.pain;
  }
  health.pain = clamp01(pain);

  const float target = clamp01(health.pain * 0.6f + (1.0f - health.blood) * 0.8f);
  if (target > health.shock) {
    health.shock =
        std::min(target, health.shock + params_.shock_response_per_s * std::max(dt, 0.0f));
  } else {
    health.shock = std::max(target, health.shock - params_.shock_decay_per_s * std::max(dt, 0.0f));
  }
  health.shock = clamp01(health.shock);
  health.consciousness = consciousness_of(health);
}

float HealthSystem::consciousness_of(const Health& health) const {
  float value = 1.0f - health.shock * 0.8f - health.pain * 0.2f;
  if (health.blood < params_.consciousness_blood_floor) {
    value -=
        (params_.consciousness_blood_floor - health.blood) * params_.blood_consciousness_penalty;
  }
  return clamp01(value);
}

std::size_t HealthSystem::merge_slot(const Health& health) const {
  if (health.wounds.empty()) {
    return kInvalidWoundIndex;
  }
  std::size_t weakest = 0;
  float weakest_score = health.wounds[0].pain + health.wounds[0].bleeding;
  for (std::size_t i = 1; i < health.wounds.size(); ++i) {
    const float score = health.wounds[i].pain + health.wounds[i].bleeding;
    if (score < weakest_score) {
      weakest = i;
      weakest_score = score;
    }
  }
  return weakest;
}

bool close_wound(BodyState& state, std::size_t wound_index) {
  return HealthSystem{}.close_wound(state, wound_index);
}

} // namespace nd::body
