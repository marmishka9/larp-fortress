#pragma once

// ---------------------------------------------------------------------------
// src/combat/squad/squad.hpp — отряды и приказы (M7-SQUAD-01, M7-SQUAD-02).
//
// Зона: src/combat/squad/** (AGENTS.md §2). Контракт: include/contracts/combat.hpp
// (SquadOrder/Squad) и include/contracts/world.hpp (Vec3i).
//
// Назначение (docs/SPEC.md §12.5):
//   * отряды 1..10 человек, роли и построения;
//   * приказы move/hold/guard/attack/focus fire/retreat/cover + escort/patrol;
//   * построения поворачиваются по направлению (SquadFacing): строй занимает
//     слоты вокруг якоря с учётом ориентации;
//   * attack/focus fire ведут отряд к позиции выбранной цели (move/retreat —
//     к точке приказа), hold/guard стоят на месте;
//   * патруль и тревога;
//   * мораль и слаженность: потери, ранения и разброс снижают, строй и тревога
//     восстанавливают; каждая следующая потеря бьёт по морали сильнее;
//   * выдача целей (EntityId) и позиций (Vec3i) каждому живому члену;
//   * без рендера и без глобального состояния: всё живёт в SquadSystem,
//     tick() вызывается 20 Гц (один базовый тик).
//
// Детерминизм: выбор врага не зависит от порядка set_enemies — при равной
// дистанции побеждает меньший EntityId; построения и Scatter хешируются только
// от EntityId/индекса; tick() не читает время и не аллоцирует.
//
// SquadSystem не двигает членов сам: движение остаётся за системами движения.
// Он только публикует цель перемещения (`SquadMember::target_pos`), цель боя
// (`SquadMember::target`) и флаги (`moving`/`routed`). Позиция члена приходит
// снаружи через set_member_position().
//
// Ёмкость — фиксированная: 128 отрядов по 10 человек (задача требует >= 100
// отрядов на перф-тесте). Горячий путь tick() не аллоцирует.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/combat.hpp"
#include "contracts/core.hpp"
#include "contracts/world.hpp"

namespace nd {

using SquadId = std::uint16_t;
inline constexpr SquadId kInvalidSquad = 0;

// Отряд 1..10 человек (docs/SPEC.md §12.5). 128 слотов покрывают требование
// перф-теста (100 отрядов) и дают запас.
inline constexpr std::uint16_t kMaxSquads = 128;
inline constexpr std::size_t kMaxSquadMembers = 10;

// Мораль и слаженность — 0..100.
inline constexpr std::uint8_t kSquadMoraleMax = 100;
inline constexpr std::uint8_t kSquadInitialCohesion = 50;
// Ниже порога отряд ломается и уходит в отступление.
inline constexpr std::uint8_t kSquadRoutMorale = 30;

// Потери и ранения.
inline constexpr std::uint8_t kSquadCasualtyMoraleLoss = 25;
inline constexpr std::uint8_t kSquadCasualtyCohesionLoss = 15;
inline constexpr std::uint8_t kSquadWoundMoraleLoss = 5; // на единицу severity
inline constexpr std::uint8_t kSquadWoundCohesionLoss = 2;
// Каждая следующая потеря давит на мораль сильнее: 25, 28, 31, ... Пока
// отряд мал, потери заметнее; коэффициент мал, чтобы ряд не «схлопывался».
inline constexpr std::uint8_t kSquadLossMoraleBias = 3;

// Дальность обнаружения целей (тайлы, евклидово расстояние).
inline constexpr std::int32_t kSquadEngagementRange = 64;
// Как часто пересматриваются цели боя (0.5 с при 20 Гц): дешевле и не дёргает
// бойцов между равными целями каждый тик.
inline constexpr std::uint32_t kSquadTargetRefreshTicks = 10;
// Полупериод патруля: 200 тиков = 10 с на точку при 20 Гц.
inline constexpr std::uint32_t kSquadPatrolDwellTicks = 200;
// Восстановление морали: 1 пункт раз в 2 с (тревога ускоряет вдвое).
inline constexpr std::uint32_t kSquadMoraleRecoveryTicks = 40;
// Слаженность меняется медленно: пересчёт раз в 4 тика (5 Гц) дешевле и на
// поведение не влияет.
inline constexpr std::uint32_t kSquadCohesionUpdateTicks = 4;

enum class SquadRole : std::uint8_t {
  Leader = 0,
  Rifleman = 1,
  Scout = 2,
  Medic = 3,
  Heavy = 4,
  Engineer = 5,
  Count = 6,
};

enum class SquadFormation : std::uint8_t {
  Line = 0,
  Column = 1,
  Wedge = 2,
  File = 3,
  Scatter = 4,
  Count = 5,
};

// Ориентация строя: куда смотрит «перед» отряда (локальная +x). Построения
// поворачиваются на 90°, чтобы Line/Column/Wedge/File смотрели в нужную
// сторону, не меняя геометрию. East — значение по умолчанию, поэтому старые
// тесты и сохранения (без поля facing) ведут себя как раньше.
enum class SquadFacing : std::uint8_t {
  East = 0,
  South = 1,
  West = 2,
  North = 3,
  Count = 4,
};

constexpr bool valid_facing(SquadFacing facing) noexcept {
  return facing == SquadFacing::East || facing == SquadFacing::South ||
         facing == SquadFacing::West || facing == SquadFacing::North;
}

// Расширение контрактного SquadOrder: escort и patrol не входят в замороженный
// enum, но нужны по §12.5. Для контрактного `Squad::order` они отображаются в
// Guard (см. order_from_command).
enum class SquadCommand : std::uint8_t {
  Hold = 0,
  Move = 1,
  Guard = 2,
  Attack = 3,
  FocusFire = 4,
  Retreat = 5,
  Cover = 6,
  Escort = 7,
  Patrol = 8,
};

constexpr SquadCommand command_from_order(SquadOrder order) noexcept {
  switch (order) {
  case SquadOrder::Hold:
    return SquadCommand::Hold;
  case SquadOrder::Move:
    return SquadCommand::Move;
  case SquadOrder::Guard:
    return SquadCommand::Guard;
  case SquadOrder::Attack:
    return SquadCommand::Attack;
  case SquadOrder::FocusFire:
    return SquadCommand::FocusFire;
  case SquadOrder::Retreat:
    return SquadCommand::Retreat;
  case SquadOrder::Cover:
    return SquadCommand::Cover;
  }
  return SquadCommand::Hold;
}

constexpr SquadOrder order_from_command(SquadCommand command) noexcept {
  switch (command) {
  case SquadCommand::Hold:
    return SquadOrder::Hold;
  case SquadCommand::Move:
    return SquadOrder::Move;
  case SquadCommand::Guard:
    return SquadOrder::Guard;
  case SquadCommand::Attack:
    return SquadOrder::Attack;
  case SquadCommand::FocusFire:
    return SquadOrder::FocusFire;
  case SquadCommand::Retreat:
    return SquadOrder::Retreat;
  case SquadCommand::Cover:
    return SquadOrder::Cover;
  case SquadCommand::Escort:
  case SquadCommand::Patrol:
    return SquadOrder::Guard;
  }
  return SquadOrder::Hold;
}

constexpr bool command_wants_targets(SquadCommand command) noexcept {
  switch (command) {
  case SquadCommand::Attack:
  case SquadCommand::FocusFire:
  case SquadCommand::Guard:
  case SquadCommand::Cover:
  case SquadCommand::Escort:
  case SquadCommand::Patrol:
    return true;
  case SquadCommand::Hold:
  case SquadCommand::Move:
  case SquadCommand::Retreat:
    return false;
  }
  return false;
}

// Приказы, для которых цель перемещения — позиция врага, а не точка приказа.
constexpr bool command_advances_to_target(SquadCommand command) noexcept {
  return command == SquadCommand::Attack || command == SquadCommand::FocusFire;
}

constexpr bool tile_equal(Vec3i a, Vec3i b) noexcept {
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

// Состояние одного члена. `pos` обновляет движение (set_member_position),
// `target_pos` и `target` выдаёт этот модуль.
struct SquadMember {
  EntityId entity = kNoEntity;
  SquadRole role = SquadRole::Rifleman;
  Vec3i pos{};
  Vec3i target_pos{};
  EntityId target = kNoEntity;
  bool alive = true;
  bool routed = false;
  bool moving = false;
};

struct SquadState {
  bool active = false;
  std::uint8_t member_count = 0;
  std::array<SquadMember, kMaxSquadMembers> members{};

  // Контрактный приказ (для save/UI) и расширенный приказ модуля.
  SquadOrder order = SquadOrder::Hold;
  SquadCommand command = SquadCommand::Hold;
  Vec3i order_pos{};
  Vec3i patrol_a{};
  Vec3i patrol_b{};
  EntityId focus_target = kNoEntity;
  EntityId escort_target = kNoEntity;
  SquadFormation formation = SquadFormation::Line;
  SquadFacing facing = SquadFacing::East;

  std::uint8_t morale = kSquadMoraleMax;
  std::uint8_t cohesion = kSquadInitialCohesion;
  std::uint32_t losses = 0;

  bool alarm = false;
  bool routed = false;

  // Тик последнего пересмотра целей боя (0 = пересмотреть на ближайшем тике).
  Tick last_target_tick = 0;
  // target_pos нужно пересчитать (сменились приказ, строй или состав).
  bool goals_dirty = true;
};

// Позиция известной сущности (враг или сопровождаемый союзник).
struct EnemyContact {
  EntityId id = kNoEntity;
  Vec3i pos{};
};

// Система отрядов. Один экземпляр — одно состояние мира; глобальных
// переменных нет. Все методы дешёвые, tick() — горячий путь без аллокаций.
class SquadSystem {
public:
  SquadSystem() = default;

  // Создаёт отряд в свободном слоте, возвращает 1..kMaxSquads или 0, если
  // слотов нет. destroy_squad освобождает слот.
  SquadId create_squad(SquadFormation formation = SquadFormation::Line) noexcept;
  bool destroy_squad(SquadId id) noexcept;

  bool add_member(SquadId id, EntityId entity, SquadRole role = SquadRole::Rifleman) noexcept;
  bool remove_member(SquadId id, EntityId entity) noexcept;

  // Потери и ранения: снижают мораль/слаженность; потеря ниже порога ломает
  // отряд (routed), и он получает приказ Retreat.
  bool report_casualty(SquadId id, EntityId entity) noexcept;
  bool report_wounded(SquadId id, EntityId entity, std::uint8_t severity = 1) noexcept;

  // Приказы. `pos` — точка сбора/движения (для Retreat — точка отхода).
  bool set_order(SquadId id, SquadOrder order, Vec3i pos) noexcept;
  bool set_command(SquadId id, SquadCommand command, Vec3i pos) noexcept;
  bool set_formation(SquadId id, SquadFormation formation) noexcept;
  // Поворот строя. Count — недопустимое значение (возвращает false).
  bool set_facing(SquadId id, SquadFacing facing) noexcept;

  // Назначить цель сосредоточенного огня. Включает приказ FocusFire.
  bool set_focus_target(SquadId id, EntityId target) noexcept;
  // Сопровождать сущность; её позиция приходит в set_entity_position.
  bool set_escort_target(SquadId id, EntityId target) noexcept;
  // Патруль между двумя точками (команда Patrol).
  bool set_patrol(SquadId id, Vec3i a, Vec3i b) noexcept;
  // Тревога ускоряет восстановление морали и повышает слаженность.
  bool set_alarm(SquadId id, bool alarm) noexcept;

  // Обновить позицию члена (вызывает движение).
  bool set_member_position(SquadId id, EntityId entity, Vec3i pos) noexcept;

  // Снимок целей боя и позиций союзников. set_enemies копирует список;
  // tick() только читает. clear_enemies убирает все цели.
  void set_enemies(const std::vector<EnemyContact>& enemies);
  void clear_enemies() noexcept;
  // Позиция сущности для escort/patrol/focus (враги и союзники).
  void set_entity_position(EntityId id, Vec3i pos);

  // Один базовый тик 20 Гц. Не блокирует, не аллоцирует, не бросает.
  void tick() noexcept;

  // Доступ для систем, save и тестов.
  const SquadState* squad(SquadId id) const noexcept;
  const SquadMember* member(SquadId id, std::size_t index) const noexcept;
  SquadId find_member(EntityId entity) const noexcept;
  std::uint8_t morale(SquadId id) const noexcept;
  std::uint8_t cohesion(SquadId id) const noexcept;
  // Сколько членов ещё живо (0 для неактивного отряда).
  std::uint8_t alive_count(SquadId id) const noexcept;
  // Доля живых 0..100 (0 для пустого/неактивного отряда). Удобно для UI,
  // save и проверки «мораль падает от потерь».
  std::uint8_t strength_ratio(SquadId id) const noexcept;
  // Отряд полностью потерян (был хотя бы один член, все мертвы).
  bool wiped(SquadId id) const noexcept;
  bool routed(SquadId id) const noexcept;
  Tick tick_count() const noexcept {
    return tick_;
  }

private:
  struct TrackedEntity {
    EntityId id = kNoEntity;
    Vec3i pos{};
  };

  SquadState* mutable_squad(SquadId id) noexcept;

  Vec3i squad_anchor(const SquadState& state) const noexcept;
  Vec3i formation_slot(const SquadState& state, std::size_t index, Vec3i anchor) const noexcept;
  Vec3i rotate_slot(SquadFacing facing, int dx, int dy, Vec3i anchor) const noexcept;
  Vec3i attack_goal(const SquadState& state, const SquadMember& member, std::size_t index,
                    Vec3i fallback) const noexcept;
  EntityId nearest_enemy(Vec3i from) const noexcept;
  bool enemy_position(EntityId id, Vec3i& out) const noexcept;
  bool tracked_position(EntityId id, Vec3i& out) const noexcept;

  void refresh_targets(SquadState& state) noexcept;
  void update_goals(SquadState& state) noexcept;
  void update_cohesion(SquadState& state) noexcept;
  bool maybe_rout(SquadState& state) noexcept;

  std::array<SquadState, kMaxSquads> squads_{};
  std::vector<EnemyContact> enemies_;
  std::vector<TrackedEntity> tracked_;
  Tick tick_ = 0;
};

} // namespace nd
