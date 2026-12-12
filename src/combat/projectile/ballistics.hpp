#pragma once

// ---------------------------------------------------------------------------
// src/combat/projectile/ballistics.hpp — баллистика и попадания
// (задача M7-BALLISTICS-01).
//
// Зона: src/combat/projectile/** (AGENTS.md §2). Контракты
// include/contracts/{combat,entities,world,core}.hpp не меняются: система
// использует Projectile/DamageEvent/WoundType и Body/BodyPart как есть.
//
// Модель (docs/SPEC.md §12.1–12.3):
//   * снаряд живёт в PHYSICS-пространстве (метры, м/с) и двигается шагами
//     `tick_seconds` (20 Гц). За тик путь не «телепортируется»: отрезок
//     pos -> next разбивается на подшаги не длиннее `max_substep_m` (по
//     умолчанию один тайл, 2 м), и на каждом подшаге ищется ближайшее
//     пересечение с тайлами (DDA Amanatides–Woo) и с AABB-силуэтами целей
//     (slab-test). Пуля 400 м/с за тик проходит 20 м, но стену толщиной в тайл
//     не проскакивает;
//   * гравитация и сопротивление воздуха интегрируются на каждом подшаге
//     (полунеявный шаг по скорости + трапеция по пути). `Projectile::energy_j`
//     пересчитывается из 0.5*m*|v|^2 и отражает энергию на текущий момент;
//   * попадание в геометрию: вход в сплошной тайл. Сплошной — `type ==
//     kTileTypeWall` (2, как в src/world/path/path_cost.hpp) либо флаг
//     `kTileFlagBlocking` (bit 0). Настильный удар (cos падения меньше
//     `ricochet_cos_threshold`, по умолчанию 75°) даёт рикошет: скорость
//     отражается от нормали грани и умножается на restitution, число отскоков
//     ограничено `max_ricochets`. Иначе снаряд останавливается, и
//     DamageEvent не создаётся — «выстрел в стену» урона не наносит;
//   * попадание в цель: сначала броня (плоская, сопротивление 0..1). Если
//     `penetration <= armor_resistance` — пробития нет (armor_stops, без
//     события). Иначе в тело идут остаток `penetration - resistance` и энергия
//     `energy * (1 - resistance)`;
//   * локализация (DF-like): часть тела выбирается детерминированно по `size`
//     частей из Rng системы (таксономия BodyPartDef в runtime-части отсутствует
//     по контракту entities.hpp), слой — `tissue_layer_at(part, depth)`, где
//     `depth = penetration * penetration_depth_m` (0.30 м при penetration 1).
//     Сквозное пробитие остаётся на самом глубоком слое; часть без слоёв
//     получает kNoTissueLayer;
//   * укрытие/позиция: силуэт цели — AABB; `cover` (0..1) отсекает нижнюю
//     часть силуэта (цель за укрытием), поэтому выстрел в нижнюю половину тела
//     в укрытие не попадает;
//   * подавление: пуля, прошедшая мимо цели ближе `suppression_radius_m`,
//     добавляет подавление 0..1 пропорционально близости и энергии.
//     `suppression_penalty()` — это слагаемое `suppression_penalty` из формулы
//     docs/SPEC.md §12.2 (множитель 1 - penalty); оно затухает во времени;
//   * система НЕ трогает Body/Health и ничего не лечит: попадание — это только
//     DamageEvent. Раны, кровопотеря и смерть — entities::body::HealthSystem.
//
// Аллокации: все векторы резервируются в конструкторе/spawn; tick память не
// растит (сборка мусора — erase-remove по уже выделенному буферу, events
// очищаются и переиспользуются).
// ---------------------------------------------------------------------------

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/combat.hpp"
#include "contracts/core.hpp"
#include "contracts/entities.hpp"
#include "contracts/world.hpp"

namespace nd::combat {

// ---------------------------------------------------------------------------
// Тайлы: трактовка `Tile::flags` не заморожена в контракте world.hpp.
// Здесь повторены правила path-модуля (src/world/path/path_cost.hpp): тип 2 —
// стена, бит 0 — «блокирует». Дублирование сознательное: межмодульные
// включения из src/<module>/** запрещены (AGENTS.md §2), а физика снаряда
// должна быть согласована с навигацией.
// ---------------------------------------------------------------------------
inline constexpr std::uint8_t kTileTypeWall = 2;
inline constexpr std::uint16_t kTileFlagBlocking = 1u << 0;

// Центр тайла в метрах PHYSICS-пространства.
inline Vec3f tile_center_m(Vec3i tile) noexcept {
  return Vec3f{(static_cast<float>(tile.x) + 0.5f) * kTileSizeX,
               (static_cast<float>(tile.y) + 0.5f) * kTileSizeY,
               (static_cast<float>(tile.z) + 0.5f) * kTileSizeZ};
}

// Компонент тайлового индекса из метров. Ограничение диапазоном Vec3i
// (int16) не даёт UB при испорченной позиции и не «заворачивает» координату.
inline std::int16_t tile_index_component(float metres, float tile_size) noexcept {
  if (!(tile_size > 0.0f)) {
    return 0;
  }
  const float index = std::floor(metres / tile_size);
  if (!(index > -32768.0f)) { // NaN, -inf, слишком далеко влево
    return -32768;
  }
  if (index > 32767.0f) {
    return 32767;
  }
  return static_cast<std::int16_t>(index);
}

// Тайл, в котором лежит точка PHYSICS-пространства.
inline Vec3i tile_of(Vec3f pos) noexcept {
  return Vec3i{tile_index_component(pos.x, kTileSizeX), tile_index_component(pos.y, kTileSizeY),
               tile_index_component(pos.z, kTileSizeZ)};
}

// Полностью перекрывает путь снаряда (см. комментарий выше о битах flags).
inline bool tile_solid(const Tile& tile) noexcept {
  if (tile.type == kTileTypeWall) {
    return true;
  }
  return (tile.flags & kTileFlagBlocking) != 0;
}

// Кинетическая энергия снаряда в джоулях.
inline float kinetic_energy_j(const Projectile& projectile) noexcept {
  const float speed2 = projectile.vel.x * projectile.vel.x + projectile.vel.y * projectile.vel.y +
                       projectile.vel.z * projectile.vel.z;
  const float energy = 0.5f * projectile.mass * speed2;
  return energy > 0.0f ? energy : 0.0f; // NaN и отрицательная масса -> 0
}

// Самый глубокий слой части, которого достигает `depth_m` от поверхности.
// `depth_m <= 0` и часть без слоёв дают kNoTissueLayer (не «угадываем» кожу).
inline std::uint8_t tissue_layer_at(const BodyPart& part, float depth_m) noexcept {
  if (part.tissue_count == 0 || !(depth_m > 0.0f)) {
    return kNoTissueLayer;
  }
  std::size_t limit = static_cast<std::size_t>(part.tissue_count);
  if (limit > kMaxTissueLayers) {
    limit = kMaxTissueLayers;
  }
  std::uint8_t reached = 0;
  float top = 0.0f;
  for (std::size_t i = 0; i < limit; ++i) {
    top += part.tissues[i].thickness_m;
    if (depth_m >= top) {
      reached = static_cast<std::uint8_t>(i);
    } else {
      break;
    }
  }
  return reached;
}

// ---------------------------------------------------------------------------
// Параметры модели. Все единицы SI: секунды, метры, м/с, джоули, доли 0..1.
// ---------------------------------------------------------------------------
struct BallisticsConfig {
  float tick_seconds = 1.0f / static_cast<float>(kBaseTickHz); // 0.05 с
  Vec3f gravity{0.0f, 0.0f, -9.81f};                           // м/с^2
  float air_drag_per_s = 0.02f;                                // линейное сопротивление, 1/с
  float max_substep_m = kTileSizeX;                            // 2 м: ни один тайл не пропускается
  std::uint32_t max_substeps = 64;                             // потолок на тик

  float max_range_m = 400.0f;  // дальше снаряд снимается
  float min_speed_mps = 1.0f;  // медленнее — снимается
  float max_lifetime_s = 0.0f; // 0 = без ограничения по времени

  float penetration_depth_m = 0.30f; // глубина тканей при penetration == 1
  float energy_reference_j = 100.0f; // энергия «полновесного» попадания (для подавления)

  float ricochet_cos_threshold = 0.259f; // cos 75°: настильнее — рикошет
  float restitution = 0.45f;             // доля скорости после отскока
  std::uint32_t max_ricochets = 2;       // отскоков на снаряд

  float suppression_radius_m = 1.5f;    // «пролетело рядом»
  float suppression_per_miss = 0.25f;   // прибавка за пролёт вплотную
  float suppression_decay_per_s = 0.6f; // затухание в секунду

  std::uint64_t rng_seed = 0x9E3779B97F4A7C15ull; // выбор части тела, детерминизм
};

// ---------------------------------------------------------------------------
// Цель баллистики: силуэт (AABB в метрах) + необязательное тело.
//
// `body` — заимствованный указатель; цель перерегистрируется на тик
// (`clear_targets()` + `add_target()`), поэтому владение остаётся у ECS и
// система ничего не освобождает. `cover` отсекает нижнюю часть силуэта,
// `armor_resistance` — плоская броня 0..1 (покрытие/слои придут из data позже).
// ---------------------------------------------------------------------------
struct BallisticTarget {
  EntityId id = kNoEntity;
  Vec3f center{};                         // метры
  Vec3f half_extent{0.25f, 0.25f, 0.85f}; // метры, половина силуэта
  const Body* body = nullptr;             // заимствовано; nullptr = часть по умолчанию
  BodyPartId fallback_part = 1;           // часть, если тела нет
  float cover = 0.0f;                     // 0..1, нижняя часть за укрытием
  float armor_resistance = 0.0f;          // 0..1, нужно penetration > resistance
  bool alive = true;
};

// Живой снаряд: контрактный Projectile плюс состояние, которое контракту не
// нужно (происхождение, путь, отскоки, тип раны).
struct ProjectileState {
  Projectile projectile;
  Vec3i origin{}; // тайл источника: попадает в DamageEvent::from
  float travelled_m = 0.0f;
  float age_s = 0.0f;
  std::uint32_t ricochets = 0;
  WoundType wound = WoundType::Gunshot;
  bool alive = true;
};

// Счётчики за последний tick (не накопительные).
struct BallisticsStats {
  std::uint32_t active = 0;
  std::uint32_t impacts = 0;       // остановлен геометрией
  std::uint32_t ricochets = 0;     // отскоков за тик
  std::uint32_t armor_stops = 0;   // броня не пробита
  std::uint32_t damage_events = 0; // попаданий в тело
  std::uint32_t expired = 0;       // дальность/время/выход из мира
  std::uint32_t suppression_events = 0;
};

// ---------------------------------------------------------------------------
// BallisticsSystem — один тик 20 Гц.
//
// Порядок: затухание подавления -> полёт снарядов (swept-ray, гравитация,
// рикошет, броня, локализация, DamageEvent) -> подавление от пролётов ->
// компактизация. События живут до следующего tick().
// ---------------------------------------------------------------------------
class BallisticsSystem {
public:
  explicit BallisticsSystem(BallisticsConfig config = {}, std::size_t capacity = 256);

  BallisticsConfig& config() noexcept {
    return config_;
  }
  const BallisticsConfig& config() const noexcept {
    return config_;
  }

  // Возвращает индекс снаряда в projectiles(). `wound` — тип раны для
  // DamageEvent (обычно из AmmoDef; в контракте v0 его нет).
  std::size_t spawn(const Projectile& projectile, WoundType wound = WoundType::Gunshot);
  void clear_projectiles() noexcept {
    projectiles_.clear();
  }
  const std::vector<ProjectileState>& projectiles() const noexcept {
    return projectiles_;
  }

  void add_target(const BallisticTarget& target);
  void clear_targets() noexcept {
    targets_.clear();
  }
  const std::vector<BallisticTarget>& targets() const noexcept {
    return targets_;
  }
  BallisticTarget* target(EntityId id) noexcept;
  const BallisticTarget* target(EntityId id) const noexcept;

  void tick(const World& world);

  // DamageEvent текущего тика: применяет entities::body::HealthSystem, не мы.
  const std::vector<DamageEvent>& events() const noexcept {
    return events_;
  }
  const BallisticsStats& stats() const noexcept {
    return stats_;
  }

  // Подавление цели 0..1 и слагаемое из формулы попадания §12.2.
  float suppression(EntityId entity) const noexcept;
  float suppression_penalty(EntityId entity) const noexcept {
    return suppression(entity);
  }

  // Полный сброс состояния (сид Rng восстанавливается): для сцен и тестов.
  void reset() noexcept;

private:
  struct SuppressionEntry {
    std::uint32_t entity = 0; // сырое значение EntityId
    float value = 0.0f;
  };

  // true — снаряд попал в тело (тогда подавление за пролёт не начисляется).
  bool step(ProjectileState& state, const World& world, float dt);
  bool resolve_wall_hit(ProjectileState& state, Vec3f point, Vec3f normal);
  void resolve_target_hit(ProjectileState& state, const BallisticTarget& target);
  void add_near_miss_suppression(const ProjectileState& state, Vec3f from, Vec3f to);
  void add_suppression(EntityId entity, float amount);
  void decay_suppression(float dt);
  void compact() noexcept;
  const BodyPart* pick_part(const BallisticTarget& target);

  BallisticsConfig config_;
  Rng rng_{};
  std::vector<ProjectileState> projectiles_;
  std::vector<BallisticTarget> targets_;
  std::vector<SuppressionEntry> suppression_;
  std::vector<DamageEvent> events_;
  BallisticsStats stats_{};
};

} // namespace nd::combat
