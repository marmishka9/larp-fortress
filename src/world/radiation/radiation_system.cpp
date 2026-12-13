// ---------------------------------------------------------------------------
// src/world/radiation/radiation_system.cpp — шаг радиации, дозы и заражения
// (M9-RADIATION-01/02).
//
// Зона: src/world/radiation/** (AGENTS.md §2). См. radiation_system.hpp — модель.
//
// Реализация без плотных временных буферов: диффузия идёт Gauss-Seidel прямо
// по полю (из «горячего» тайла в соседа), поэтому второго массива на размер
// мира нет. Инвариант: пока тайл в active_, field_[тайл] > 0; ноль появляется
// только в compact_field() в конце шага, поэтому повторного добавления в
// активное множество не бывает.
// ---------------------------------------------------------------------------

#include "radiation_system.hpp"

#include <cmath>
#include <cstddef>

namespace nd {

namespace {

constexpr int kNeighborOffsets[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                        {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};

// Ниже этого значения поле считается нулевым и тайл уходит из активного
// множества. Доля единиц дозы/с, потерянная на округлении, не наблюдаема.
constexpr float kFieldEpsilon = 1.0e-4f;

// Вывод защиты из плотности: свинец (11340 кг/м3) поглощает почти всё.
constexpr float kLeadDensityKgM3 = 11340.0f;
constexpr float kMaxShielding = 0.999f;

// radioactivity_bq_kg (Бк/кг) -> единицы дозы/с одного тайла материала.
constexpr float kBqKgToDoseRate = 1.0e-6f;

float clampf(float value, float lo, float hi) noexcept {
  return value < lo ? lo : (value > hi ? hi : value);
}

// Линейный прогресс value из [lo, hi] в 0..1 (0 при value <= lo, 1 при hi).
float ramp01(float value, float lo, float hi) noexcept {
  if (!(hi > lo)) {
    return value >= hi ? 1.0f : 0.0f;
  }
  const float t = (value - lo) / (hi - lo);
  return clampf(t, 0.0f, 1.0f);
}

} // namespace

// ---------------------------------------------------------------------------
// Настройка
// ---------------------------------------------------------------------------

void RadiationSystem::set_registry(const Registry& registry) {
  registry_ = registry;
  has_registry_ = true;
  // Выведенные из дефов записи перечитываем; явные (set_material) не трогаем.
  for (MaterialEntry& entry : by_material_) {
    if (!entry.explicit_set) {
      entry.resolved = false;
    }
  }
  if (sickness_condition_ == kInvalidDef) {
    const DefId found = registry_.find("condition:radiation_sickness");
    if (found != kInvalidDef) {
      sickness_condition_ = found;
    }
  }
}

void RadiationSystem::set_material(DefId material, const RadiationMaterialProps& props) {
  if (material == kInvalidDef) {
    return;
  }
  if (material >= by_material_.size()) {
    by_material_.resize(static_cast<std::size_t>(material) + 1);
  }
  MaterialEntry& entry = by_material_[material];
  entry.props = props;
  entry.props.shielding = clampf(entry.props.shielding, 0.0f, kMaxShielding);
  entry.resolved = true;
  entry.explicit_set = true;
}

const RadiationMaterialProps* RadiationSystem::material(DefId material) {
  if (material == kInvalidDef) {
    return nullptr;
  }
  return &resolved_entry(material).props;
}

const RadiationSystem::MaterialEntry& RadiationSystem::resolved_entry(DefId material) {
  // Материал 0/неизвестный: пустая запись без роста by_material_ (воздух).
  static const MaterialEntry kEmpty{};
  if (material == kInvalidDef) {
    return kEmpty;
  }
  if (material >= by_material_.size()) {
    by_material_.resize(static_cast<std::size_t>(material) + 1);
  }
  MaterialEntry& entry = by_material_[material];
  if (entry.resolved) {
    return entry;
  }

  entry.resolved = true;
  entry.props = RadiationMaterialProps{};

  const MaterialDef* def = has_registry_ ? registry_.material(material) : nullptr;
  if (def != nullptr) {
    if (def->radioactivity_bq_kg > 0.0f) {
      entry.props.source_rate = def->radioactivity_bq_kg * kBqKgToDoseRate;
    }
    if (def->density_kg_m3 > 0.0f) {
      entry.props.shielding = clampf(def->density_kg_m3 / kLeadDensityKgM3, 0.0f, kMaxShielding);
    }
  }
  return entry;
}

RadiationSystem::MaterialEntry RadiationSystem::entry_for(DefId material) {
  return resolved_entry(material);
}

float RadiationSystem::material_shielding(DefId material) {
  if (material == kInvalidDef) {
    return 0.0f;
  }
  return clampf(resolved_entry(material).props.shielding, 0.0f, kMaxShielding);
}

float RadiationSystem::tile_shielding(World& world, Vec3i pos) {
  const Tile& tile = world.at(pos);
  if (tile.material == 0) {
    return 0.0f;
  }
  return material_shielding(static_cast<DefId>(tile.material));
}

// ---------------------------------------------------------------------------
// Источники
// ---------------------------------------------------------------------------

bool RadiationSystem::add_source(Vec3i pos, float rate, std::uint32_t ticks) {
  if (!(rate > 0.0f)) {
    return false;
  }
  Source source;
  source.pos = pos;
  source.rate = rate;
  source.ticks_left = ticks;
  sources_.push_back(source);
  return true;
}

bool RadiationSystem::add_isotope(Vec3i pos, float rate, float half_life_s, std::uint32_t ticks) {
  if (!(rate > 0.0f)) {
    return false;
  }
  Source source;
  source.pos = pos;
  source.rate = rate;
  source.half_life_s = half_life_s > 0.0f ? half_life_s : 0.0f;
  source.ticks_left = ticks;
  sources_.push_back(source);
  return true;
}

bool RadiationSystem::add_material_source(Vec3i pos, DefId material, float kilograms) {
  if (!(kilograms > 0.0f)) {
    return false;
  }
  const MaterialEntry entry = entry_for(material);
  const float rate = entry.props.source_rate * kilograms;
  if (!(rate > 0.0f)) {
    return false;
  }
  return add_source(pos, rate);
}

std::size_t RadiationSystem::clear_sources(Vec3i pos) {
  std::size_t removed = 0;
  for (Source& source : sources_) {
    if (source.alive && source.pos.x == pos.x && source.pos.y == pos.y && source.pos.z == pos.z) {
      source.alive = false;
      ++removed;
    }
  }
  if (removed > 0) {
    compact_sources();
  }
  return removed;
}

// ---------------------------------------------------------------------------
// Заражение
// ---------------------------------------------------------------------------

bool RadiationSystem::emit(World& world, Vec3i pos, float amount) {
  if (!(amount > 0.0f) || !world.in_bounds(pos)) {
    return false;
  }
  ensure_grid(world);

  ContaminationCell* found = nullptr;
  for (ContaminationCell& cell : contamination_) {
    if (cell.alive && cell.pos.x == pos.x && cell.pos.y == pos.y && cell.pos.z == pos.z) {
      found = &cell;
      break;
    }
  }
  if (found == nullptr) {
    ContaminationCell cell;
    cell.pos = pos;
    cell.amount = amount;
    contamination_.push_back(cell);
  } else {
    found->amount += amount;
  }

  const std::size_t index = linear(pos);
  const bool was_zero = field_[index] <= 0.0f;
  field_[index] += amount;
  if (was_zero) {
    mark_active(index);
  }
  emitted_units_ += static_cast<std::uint64_t>(amount + 0.5f);
  return true;
}

bool RadiationSystem::decontaminate(World& world, Vec3i pos, float fraction) {
  if (!(fraction > 0.0f) || !world.in_bounds(pos)) {
    return false;
  }
  ensure_grid(world);
  const float keep = 1.0f - clampf(fraction, 0.0f, 1.0f);

  bool changed = false;
  for (ContaminationCell& cell : contamination_) {
    if (!cell.alive || cell.pos.x != pos.x || cell.pos.y != pos.y || cell.pos.z != pos.z) {
      continue;
    }
    cell.amount *= keep;
    if (cell.amount <= kFieldEpsilon) {
      cell.amount = 0.0f;
      cell.alive = false;
    }
    changed = true;
    break;
  }

  const std::size_t index = linear(pos);
  if (field_[index] > 0.0f) {
    field_[index] *= keep;
    changed = true;
  }
  if (!changed) {
    return false;
  }

  compact_contamination();
  compact_field();
  push_event(RadiationEvent{pos, RadiationEventKind::Decontaminated, field_[index], 0.0f});
  return true;
}

std::size_t RadiationSystem::decontaminate_all(World& world, float fraction) {
  if (!(fraction > 0.0f)) {
    return 0;
  }
  ensure_grid(world);
  const float keep = 1.0f - clampf(fraction, 0.0f, 1.0f);

  std::size_t affected = 0;
  for (ContaminationCell& cell : contamination_) {
    if (!cell.alive) {
      continue;
    }
    cell.amount *= keep;
    if (cell.amount <= kFieldEpsilon) {
      cell.amount = 0.0f;
      cell.alive = false;
    }
    ++affected;
  }
  for (const std::uint32_t index : active_) {
    field_[index] *= keep;
  }
  compact_contamination();
  compact_field();
  return affected;
}

float RadiationSystem::contamination_at(Vec3i pos) const noexcept {
  for (const ContaminationCell& cell : contamination_) {
    if (cell.alive && cell.pos.x == pos.x && cell.pos.y == pos.y && cell.pos.z == pos.z) {
      return cell.amount;
    }
  }
  return 0.0f;
}

std::size_t RadiationSystem::contaminated_tiles() const noexcept {
  std::size_t count = 0;
  for (const ContaminationCell& cell : contamination_) {
    if (cell.alive && cell.amount > 0.0f) {
      ++count;
    }
  }
  return count;
}

// ---------------------------------------------------------------------------
// Жители
// ---------------------------------------------------------------------------

bool RadiationSystem::add_actor(EntityId id, Vec3i pos, float shielding) {
  if (id == kNoEntity || find_actor(id) != nullptr) {
    return false;
  }
  Actor actor;
  actor.id = id;
  actor.pos = pos;
  actor.shielding = clampf(shielding, 0.0f, 1.0f);
  actors_.push_back(actor);
  return true;
}

bool RadiationSystem::set_actor_position(EntityId id, Vec3i pos) {
  Actor* actor = find_actor(id);
  if (actor == nullptr) {
    return false;
  }
  actor->pos = pos;
  return true;
}

bool RadiationSystem::set_actor_shielding(EntityId id, float shielding) {
  Actor* actor = find_actor(id);
  if (actor == nullptr) {
    return false;
  }
  actor->shielding = clampf(shielding, 0.0f, 1.0f);
  return true;
}

bool RadiationSystem::remove_actor(EntityId id) {
  for (std::size_t i = 0; i < actors_.size(); ++i) {
    if (actors_[i].id != id) {
      continue;
    }
    actors_[i] = actors_.back();
    actors_.pop_back();
    return true;
  }
  return false;
}

float RadiationSystem::actor_dose(EntityId id) const noexcept {
  const Actor* actor = find_actor(id);
  return actor != nullptr ? actor->dose : 0.0f;
}

float RadiationSystem::actor_dose_rate(EntityId id) const noexcept {
  const Actor* actor = find_actor(id);
  if (actor == nullptr) {
    return 0.0f;
  }
  // «Текущая мощность» считается из поля здесь и сейчас, а не из значения,
  // закэшированного последним шагом: иначе getter врал бы после
  // дезактивации тайла или смены защиты до следующего тика.
  return dose_rate_at(actor->pos) * (1.0f - actor->shielding);
}

bool RadiationSystem::is_sick(EntityId id) const noexcept {
  const Actor* actor = find_actor(id);
  if (actor == nullptr) {
    return false;
  }
  // Гистерезис: эпизод держится, пока доза не упадёт ниже 80% порога, иначе
  // is_sick() мигал бы на каждом шаге выведения.
  if (actor->sickness_reported) {
    return true;
  }
  return options_.sickness_threshold > 0.0f && actor->dose >= options_.sickness_threshold;
}

// ---------------------------------------------------------------------------
// Доза: стадии и симптомы (M9-RADIATION-02)
// ---------------------------------------------------------------------------

RadiationDoseStage RadiationSystem::stage_for_dose(float dose) const noexcept {
  if (!(dose > 0.0f)) {
    return RadiationDoseStage::None;
  }
  const float mild = options_.mild_dose > 0.0f ? options_.mild_dose : kRadiationMildDose;
  const float sick = options_.sickness_threshold > mild ? options_.sickness_threshold : mild;
  const float lethal = options_.lethal_dose > sick ? options_.lethal_dose : sick;
  const float severe = clampf(options_.severe_dose, sick, lethal);

  if (dose >= lethal) {
    return RadiationDoseStage::Lethal;
  }
  if (dose >= severe) {
    return RadiationDoseStage::Severe;
  }
  if (dose >= sick) {
    return RadiationDoseStage::Sick;
  }
  if (dose >= mild) {
    return RadiationDoseStage::Mild;
  }
  return RadiationDoseStage::None;
}

RadiationDoseStage RadiationSystem::actor_stage(EntityId id) const noexcept {
  const Actor* actor = find_actor(id);
  return actor != nullptr ? stage_for_dose(actor->dose) : RadiationDoseStage::None;
}

RadiationSymptoms RadiationSystem::symptoms_for_dose(float dose) const noexcept {
  RadiationSymptoms symptoms;
  if (!(dose > 0.0f)) {
    return symptoms;
  }
  const float mild = options_.mild_dose > 0.0f ? options_.mild_dose : kRadiationMildDose;
  const float sick = options_.sickness_threshold > mild ? options_.sickness_threshold : mild;
  const float lethal = options_.lethal_dose > sick ? options_.lethal_dose : sick;
  const float severe = clampf(options_.severe_dose, sick, lethal);

  if (dose >= lethal) {
    // Летальная доза: сознание уходит полностью.
    symptoms.dizziness = 1.0f;
    symptoms.nausea = 1.0f;
    symptoms.consciousness_loss = 1.0f;
    return symptoms;
  }

  // Головокружение начинается на mild_dose и доходит до нормы к severe.
  symptoms.dizziness =
      clampf(0.6f * ramp01(dose, mild, sick) + 0.4f * ramp01(dose, sick, severe), 0.0f, 1.0f);
  // Тошнота — от порога болезни к тяжёлой стадии.
  symptoms.nausea = 0.9f * ramp01(dose, sick, severe);
  // Потеря сознания — только от тяжёлой стадии к летальной.
  symptoms.consciousness_loss = 0.75f * ramp01(dose, severe, lethal);
  return symptoms;
}

RadiationSymptoms RadiationSystem::actor_symptoms(EntityId id) const noexcept {
  const Actor* actor = find_actor(id);
  return actor != nullptr ? symptoms_for_dose(actor->dose) : RadiationSymptoms{};
}

bool RadiationSystem::apply_symptoms(EntityId id, Health& health) const {
  const RadiationSymptoms symptoms = actor_symptoms(id);
  if (!(symptoms.dizziness > 0.0f) && !(symptoms.nausea > 0.0f) &&
      !(symptoms.consciousness_loss > 0.0f)) {
    return false;
  }
  if (symptoms.dizziness > health.dizziness) {
    health.dizziness = clampf(symptoms.dizziness, 0.0f, 1.0f);
  }
  if (symptoms.nausea > health.nausea) {
    health.nausea = clampf(symptoms.nausea, 0.0f, 1.0f);
  }
  const float consciousness = clampf(1.0f - symptoms.consciousness_loss, 0.0f, 1.0f);
  if (consciousness < health.consciousness) {
    health.consciousness = consciousness;
  }
  return true;
}

bool RadiationSystem::sync_health(EntityId id, Health& health) const {
  const Actor* actor = find_actor(id);
  if (actor == nullptr || sickness_condition_ == kInvalidDef) {
    return false;
  }
  float threshold = options_.sickness_threshold;
  if (!(threshold > 0.0f)) {
    threshold = kRadiationSicknessDose;
  }
  // Эпизод начался (sickness_reported) — условие держится и при частичном
  // выводе дозы ниже порога.
  if (!actor->sickness_reported && actor->dose < threshold) {
    return false;
  }

  const float span = options_.lethal_dose > threshold ? options_.lethal_dose - threshold : 1.0f;
  float severity = (actor->dose - threshold) / span;
  severity = clampf(severity, 0.0f, 1.0f);
  if (severity < 0.01f) {
    severity = 0.01f; // болезнь видна сразу после порога
  }

  for (Condition& condition : health.conditions) {
    if (condition.id != sickness_condition_) {
      continue;
    }
    if (severity > condition.severity) {
      condition.severity = severity;
    }
    return true;
  }

  Condition condition;
  condition.id = sickness_condition_;
  condition.severity = severity;
  condition.expires_tick = 0;
  health.conditions.push_back(condition);
  return true;
}

// ---------------------------------------------------------------------------
// Запуск
// ---------------------------------------------------------------------------

void RadiationSystem::update(World& world, float dt_seconds) {
  // NaN-safe: любое неположительное или NaN dt просто игнорируется.
  if (!(dt_seconds > 0.0f)) {
    return;
  }
  const float step_seconds =
      options_.tick_seconds > 0.0f ? options_.tick_seconds : kRadiationTickSeconds;
  accumulator_ += dt_seconds;

  int steps = 0;
  // Допуск гасит накопленную float-ошибку (0.1f + 0.2f + ...), чтобы шаг не
  // съедался округлением.
  while (accumulator_ + 1e-5f >= step_seconds) {
    step_once(world, step_seconds);
    accumulator_ -= step_seconds;
    if (++steps >= kRadiationMaxStepsPerUpdate) {
      accumulator_ = 0.0f; // догонять паузу бесконечными шагами нельзя
      break;
    }
  }
}

void RadiationSystem::tick(World& world) {
  const float step_seconds =
      options_.tick_seconds > 0.0f ? options_.tick_seconds : kRadiationTickSeconds;
  step_once(world, step_seconds);
}

void RadiationSystem::step_once(World& world, float dt_seconds) {
  ensure_grid(world);
  ++ticks_;

  apply_sources(world, dt_seconds);
  apply_contamination(dt_seconds);
  decay_field(dt_seconds);
  diffuse(world);
  compact_field();
  detect_hazards();
  step_actors(dt_seconds);
}

// ---------------------------------------------------------------------------
// Поле
// ---------------------------------------------------------------------------

float RadiationSystem::dose_rate_at(Vec3i pos) const noexcept {
  if (!in_grid(pos) || field_.empty()) {
    return 0.0f;
  }
  return field_[linear(pos)];
}

float RadiationSystem::chunk_max_dose(ChunkPos chunk) const noexcept {
  if (field_.empty()) {
    return 0.0f;
  }
  const int x0 = static_cast<int>(chunk.x) * Chunk::SIZE;
  const int y0 = static_cast<int>(chunk.y) * Chunk::SIZE;
  const int z0 = static_cast<int>(chunk.z) * Chunk::SIZE;
  if (x0 < 0 || y0 < 0 || z0 < 0 || x0 >= size_.x || y0 >= size_.y || z0 >= size_.z) {
    return 0.0f;
  }
  const int x1 = x0 + Chunk::SIZE < size_.x ? x0 + Chunk::SIZE : size_.x;
  const int y1 = y0 + Chunk::SIZE < size_.y ? y0 + Chunk::SIZE : size_.y;
  const int z1 = z0 + Chunk::SIZE < size_.z ? z0 + Chunk::SIZE : size_.z;

  float best = 0.0f;
  for (int z = z0; z < z1; ++z) {
    for (int y = y0; y < y1; ++y) {
      for (int x = x0; x < x1; ++x) {
        const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                        static_cast<std::int16_t>(z)};
        const float value = field_[linear(pos)];
        if (value > best) {
          best = value;
        }
      }
    }
  }
  return best;
}

bool RadiationSystem::is_active(Vec3i pos) const noexcept {
  if (!in_grid(pos) || field_.empty()) {
    return false;
  }
  return field_[linear(pos)] > 0.0f;
}

float RadiationSystem::total_field() const noexcept {
  float total = 0.0f;
  for (const std::uint32_t index : active_) {
    total += field_[index];
  }
  return total;
}

// ---------------------------------------------------------------------------
// Сброс
// ---------------------------------------------------------------------------

void RadiationSystem::reset() {
  sources_.clear();
  contamination_.clear();
  actors_.clear();
  field_.clear();
  active_.clear();
  hazard_reported_.clear();
  size_ = {};
  events_.clear();
  dropped_events_ = 0;
  accumulator_ = 0.0f;
  ticks_ = 0;
  emitted_units_ = 0;
  absorbed_dose_ = 0.0f;
}

// ---------------------------------------------------------------------------
// Внутренние шаги
// ---------------------------------------------------------------------------

void RadiationSystem::ensure_grid(const World& world) {
  if (size_.x == world.size.x && size_.y == world.size.y && size_.z == world.size.z) {
    return;
  }
  size_ = world.size;
  active_.clear();
  hazard_reported_.clear();
  field_.clear();

  std::size_t count = 0;
  if (size_.x > 0 && size_.y > 0 && size_.z > 0) {
    count = static_cast<std::size_t>(size_.x) * static_cast<std::size_t>(size_.y) *
            static_cast<std::size_t>(size_.z);
  }
  field_.assign(count, 0.0f);
  hazard_reported_.assign(count, 0);
}

bool RadiationSystem::in_grid(Vec3i p) const noexcept {
  return p.x >= 0 && p.y >= 0 && p.z >= 0 && p.x < size_.x && p.y < size_.y && p.z < size_.z;
}

std::size_t RadiationSystem::linear(Vec3i p) const noexcept {
  return (static_cast<std::size_t>(p.z) * static_cast<std::size_t>(size_.y) +
          static_cast<std::size_t>(p.y)) *
             static_cast<std::size_t>(size_.x) +
         static_cast<std::size_t>(p.x);
}

Vec3i RadiationSystem::pos_of(std::size_t index) const noexcept {
  const std::size_t sx = static_cast<std::size_t>(size_.x);
  const std::size_t sy = static_cast<std::size_t>(size_.y);
  const std::size_t x = index % sx;
  const std::size_t rest = index / sx;
  const std::size_t y = rest % sy;
  const std::size_t z = rest / sy;
  return Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
               static_cast<std::int16_t>(z)};
}

void RadiationSystem::mark_active(std::size_t index) {
  // Вызывается только для тайла, чьё поле было нулевым до записи: так индекс
  // попадает в active_ ровно один раз (см. инвариант в заголовке файла).
  active_.push_back(static_cast<std::uint32_t>(index));
}

void RadiationSystem::apply_sources(World& world, float dt_seconds) {
  if (sources_.empty()) {
    return;
  }
  for (Source& source : sources_) {
    if (!source.alive || !in_grid(source.pos)) {
      continue;
    }
    const float shield = tile_shielding(world, source.pos);
    const float rate = source.rate * (1.0f - shield);
    if (rate > 0.0f) {
      const std::size_t index = linear(source.pos);
      const bool was_zero = field_[index] <= 0.0f;
      field_[index] += rate * dt_seconds;
      if (was_zero && field_[index] > 0.0f) {
        mark_active(index);
      }
    }
    if (source.half_life_s > 0.0f) {
      source.rate *= std::exp2(-dt_seconds / source.half_life_s);
      if (!(source.rate > 0.0f)) {
        source.alive = false;
      }
    }
    if (source.ticks_left > 0) {
      --source.ticks_left;
      if (source.ticks_left == 0) {
        source.alive = false;
      }
    }
  }
  compact_sources();
}

void RadiationSystem::apply_contamination(float dt_seconds) {
  if (contamination_.empty()) {
    return;
  }
  for (ContaminationCell& cell : contamination_) {
    if (!cell.alive || !in_grid(cell.pos)) {
      continue;
    }
    const std::size_t index = linear(cell.pos);
    const bool was_zero = field_[index] <= 0.0f;
    field_[index] += cell.amount * dt_seconds;
    if (was_zero && field_[index] > 0.0f) {
      mark_active(index);
    }
    if (options_.contamination_half_life_s > 0.0f) {
      cell.amount *= std::exp2(-dt_seconds / options_.contamination_half_life_s);
    }
    if (cell.amount <= kFieldEpsilon) {
      cell.amount = 0.0f;
      cell.alive = false;
    }
  }
  compact_contamination();
}

void RadiationSystem::decay_field(float dt_seconds) {
  const float factor = options_.field_decay_per_second > 0.0f
                           ? std::exp2(-options_.field_decay_per_second * dt_seconds)
                           : 1.0f;
  if (factor >= 1.0f) {
    return;
  }
  for (const std::uint32_t index : active_) {
    field_[index] *= factor;
  }
}

void RadiationSystem::diffuse(World& world) {
  const float coefficient = clampf(options_.diffusion, 0.0f, 1.0f) / 6.0f;
  if (!(coefficient > 0.0f) || active_.empty()) {
    return;
  }

  // Новые тайлы (поле пришло соседу) обрабатываются со следующего шага:
  // снимок размера отделяет «уже активные» от «только что созданных».
  const std::size_t snapshot = active_.size();
  for (std::size_t a = 0; a < snapshot; ++a) {
    const std::size_t index = active_[a];
    float value = field_[index];
    if (!(value > kFieldEpsilon)) {
      continue;
    }
    const Vec3i pos = pos_of(index);

    for (const auto& offset : kNeighborOffsets) {
      const int nx = static_cast<int>(pos.x) + offset[0];
      const int ny = static_cast<int>(pos.y) + offset[1];
      const int nz = static_cast<int>(pos.z) + offset[2];
      if (nx < 0 || ny < 0 || nz < 0 || nx >= size_.x || ny >= size_.y || nz >= size_.z) {
        continue;
      }
      const Vec3i next{static_cast<std::int16_t>(nx), static_cast<std::int16_t>(ny),
                       static_cast<std::int16_t>(nz)};
      const std::size_t neighbour_index = linear(next);
      const float neighbour = field_[neighbour_index];
      if (value <= neighbour + kFieldEpsilon) {
        continue;
      }

      // Потенциал переноса считается до обращения к материалу соседа: если он
      // ниже eps, защита тайла (world.at + реестр) не нужна вовсе. На горячем
      // пути бюджетного сценария это большинство пар.
      float transfer = (value - neighbour) * coefficient;
      if (!(transfer > kFieldEpsilon)) {
        continue;
      }
      const float shield = tile_shielding(world, next);
      if (shield > 0.0f) {
        transfer *= (1.0f - shield);
        if (!(transfer > kFieldEpsilon)) {
          continue;
        }
      }
      if (transfer > value) {
        transfer = value;
      }

      const float remaining = value - transfer;
      if (remaining <= kFieldEpsilon) {
        // Держим поле положительным до compact_field(): ноль в active_ сделал
        // бы возможной повторную вставку индекса в этом же шаге.
        field_[index] = kFieldEpsilon;
        if (!(neighbour > 0.0f)) {
          active_.push_back(static_cast<std::uint32_t>(neighbour_index));
        }
        field_[neighbour_index] = neighbour + transfer;
        break;
      }

      field_[index] = remaining;
      field_[neighbour_index] = neighbour + transfer;
      if (!(neighbour > 0.0f)) {
        active_.push_back(static_cast<std::uint32_t>(neighbour_index));
      }
      value = remaining;
    }
  }
}

void RadiationSystem::compact_field() {
  std::size_t write = 0;
  for (std::size_t i = 0; i < active_.size(); ++i) {
    const std::uint32_t index = active_[i];
    if (field_[index] > kFieldEpsilon) {
      active_[write++] = index;
      continue;
    }
    field_[index] = 0.0f;
    if (static_cast<std::size_t>(index) < hazard_reported_.size()) {
      hazard_reported_[index] = 0;
    }
  }
  active_.resize(write);
}

void RadiationSystem::detect_hazards() {
  if (!options_.detect_hazards || options_.hazard_dose_rate <= 0.0f) {
    return;
  }
  for (const std::uint32_t index : active_) {
    if (static_cast<std::size_t>(index) >= hazard_reported_.size()) {
      continue;
    }
    const bool hot = field_[index] >= options_.hazard_dose_rate;
    std::uint8_t& reported = hazard_reported_[index];
    if (hot && reported == 0) {
      reported = 1;
      push_event(RadiationEvent{pos_of(index), RadiationEventKind::Hazard, field_[index], 0.0f});
    } else if (!hot && reported != 0) {
      reported = 0;
    }
  }
}

void RadiationSystem::step_actors(float dt_seconds) {
  // Биологическое выведение: за шаг остаётся decay от накопленной дозы.
  float decay = 1.0f;
  if (options_.dose_half_life_s > 0.0f) {
    decay = std::exp2(-dt_seconds / options_.dose_half_life_s);
  }
  float clear = 0.0f;
  if (options_.sickness_threshold > 0.0f) {
    clear = options_.sickness_threshold * kRadiationSicknessClearFraction;
  }

  for (Actor& actor : actors_) {
    const bool inside = in_grid(actor.pos);
    // Поле тайла уже несёт ослабление материалом (стены), поэтому здесь
    // учитывается только личная защита жителя.
    const float field_rate = inside ? dose_rate_at(actor.pos) : 0.0f;
    const float dose_rate = field_rate * (1.0f - actor.shielding);
    const float absorbed = dose_rate * dt_seconds;
    actor.dose += absorbed;
    absorbed_dose_ += absorbed;

    if (decay < 1.0f) {
      actor.dose *= decay;
      if (actor.dose <= kFieldEpsilon) {
        actor.dose = 0.0f;
      }
    }

    // Гистерезис эпизода: болезнь не мигает на границе порога.
    if (actor.sickness_reported && actor.dose < clear) {
      actor.sickness_reported = false;
    }
    if (!actor.sickness_reported && actor.dose >= options_.sickness_threshold) {
      actor.sickness_reported = true;
      push_event(RadiationEvent{actor.pos, RadiationEventKind::Sickness, dose_rate, actor.dose});
    }
  }
}

// ---------------------------------------------------------------------------
// Компакция и поиск
// ---------------------------------------------------------------------------

void RadiationSystem::compact_sources() {
  std::size_t write = 0;
  for (std::size_t i = 0; i < sources_.size(); ++i) {
    if (sources_[i].alive) {
      sources_[write++] = sources_[i];
    }
  }
  sources_.resize(write);
}

void RadiationSystem::compact_contamination() {
  std::size_t write = 0;
  for (std::size_t i = 0; i < contamination_.size(); ++i) {
    if (contamination_[i].alive && contamination_[i].amount > 0.0f) {
      contamination_[write++] = contamination_[i];
    }
  }
  contamination_.resize(write);
}

RadiationSystem::Actor* RadiationSystem::find_actor(EntityId id) noexcept {
  for (Actor& actor : actors_) {
    if (actor.id == id) {
      return &actor;
    }
  }
  return nullptr;
}

const RadiationSystem::Actor* RadiationSystem::find_actor(EntityId id) const noexcept {
  for (const Actor& actor : actors_) {
    if (actor.id == id) {
      return &actor;
    }
  }
  return nullptr;
}

void RadiationSystem::push_event(const RadiationEvent& event) {
  if (events_.size() >= kRadiationMaxQueuedEvents) {
    ++dropped_events_;
    return;
  }
  events_.push_back(event);
}

} // namespace nd
