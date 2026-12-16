#pragma once

// ---------------------------------------------------------------------------
// src/sim/work/work_types.hpp — общие типы работ (M4-WORK-01).
//
// Зона: src/sim/work/** (AGENTS.md §2). Контракты: include/contracts/sim.hpp,
// include/contracts/world.hpp, include/contracts/data.hpp.
//
// Здесь живут:
//   * designation kind/state — «назначение» игрока поверх контрактной работы;
//   * BuildSpec — что именно строить/сносить и из чего;
//   * WorkerState + движение по тайлам без телепортации;
//   * M46-WORK-01: причина Blocked (материалы vs недостижимость), чтобы
//     недостижимую работу не перераздавали бесконечно, и backoff-возврат
//     таких назначений в очередь после cooldown.
//
// Идентификаторы типов тайлов продублированы из src/world/path/path_cost.hpp:
// include/contracts/world.hpp пока не фиксирует числовые значения `Tile::type`
// (см. contract_request в отчёте). Пока контракт не заморожен, sim обязан
// использовать те же числа, что path/render, иначе рабочий не сможет подойти к
// цели, а стена не станет препятствием. Значения — единственный источник
// правды до появления общих констант в контракте.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/sim.hpp"
#include "contracts/world.hpp"

namespace nd {
namespace work {

// Tile type ids (mirror of src/world/path/path_cost.hpp).
inline constexpr std::uint8_t kTileTypeEmpty = 0;
inline constexpr std::uint8_t kTileTypeFloor = 1;
inline constexpr std::uint8_t kTileTypeWall = 2;
inline constexpr std::uint8_t kTileTypeRoad = 3;
inline constexpr std::uint8_t kTileTypeRamp = 4;
inline constexpr std::uint8_t kTileTypeDoor = 5;

// Tile flag bits (mirror of src/world/path/path_cost.hpp).
// Биты 0–3 уже заняты path_cost/fire/gas/pressure: blocking/door/danger/water.
// Бит 4 — sim-собственный: тайл поставлен игроком (place_tile). По нему снос
// решает, возвращать ли материалы: природная стена снимается без возврата.
inline constexpr std::uint16_t kTileFlagBlocking = 1u << 0;
inline constexpr std::uint16_t kTileFlagDoor = 1u << 1;
inline constexpr std::uint16_t kTileFlagPlayerBuilt = 1u << 4;

// Сколько абстрактных единиц работы добавляется за один вызов tick(). Один
// вызов — один «шаг» системы (на 2 Гц это половина игровой секунды); реальный
// dt придёт вместе с SystemContext в M4-CORE. Значение вынесено в константу,
// чтобы тесты и будущий планировщик не расходились.
inline constexpr std::uint32_t kWorkPerTick = 1;

// Значения по умолчанию для work_total (в тиках системы). Игрок/тесты могут
// переопределить их через параметр add_*.
inline constexpr std::uint32_t kDefaultDigWork = 8;
inline constexpr std::uint32_t kDefaultChopWork = 12;
inline constexpr std::uint32_t kDefaultBuildWork = 16;
inline constexpr std::uint32_t kDefaultRemoveWork = 8;

// Сколько тиков подряд рабочий может не сдвинуться к цели, прежде чем работа
// вернётся в пул как Blocked/Unreachable. 0 — таймаут выключен. Значение —
// компромисс: 64 тика на 2 Гц это 32 игровые секунды простоя, достаточно,
// чтобы не списывать работу из-за случайного соседа, но не «вечно».
inline constexpr std::uint32_t kDefaultStuckTicks = 64;

// Backoff для Blocked/Unreachable: раз в столько тиков назначение возвращается
// в очередь, чтобы рабочий проверил путь заново. Это даёт восстановление после
// прокопанного прохода без ручного retry() и без optimistic-перераздачи каждый
// тик; стоимость — один повторный проход к барьеру за период.
inline constexpr std::uint32_t kUnreachableRetryTicks = 64;

enum class DesignationKind : std::uint8_t {
  Dig = 0,
  Chop = 1,
  Build = 2,
  Remove = 3,
};

enum class DesignationState : std::uint8_t {
  Queued = 0,   // ждёт рабочего (материалы, если нужны, уже зарезервированы)
  Active = 1,   // назначен жителю и идёт к цели/работает
  Blocked = 2,  // не хватает материалов или цель недоступна; ждёт изменения
  Done = 3,     // завершено; запись живёт только до конца tick()
  Cancelled = 4 // отменено; запись живёт только до конца tick()
};

// Почему назначение в Blocked. Нужен, чтобы:
//   * повторная разблокировка Build по материалам не снимала блок
//     «недостижимо» каждые несколько тиков (иначе рабочий бесконечно
//     назначается на ту же отрезанную цель);
//   * `WorkSystem::retry()` знал, что проверять перед возвратом в очередь.
enum class BlockReason : std::uint8_t {
  None = 0,
  Materials = 1,   // не хватает цены постройки или мир изменился под работой
  Unreachable = 2, // рабочий не смог подойти к цели за stuck-timeout
};

// Стоимость/результат постройки или сноса.
//   * Build:  tile_type — что поставить; item/material/count — цена;
//   * Remove: tile после очистки возвращает item/material/count в склад.
struct BuildSpec {
  std::uint8_t tile_type = kTileTypeWall;
  DefId material = 0;
  DefId item = 0;
  std::uint16_t item_count = 0;
};

// Максимум хранимых завершений. Старые записи вытесняются, чтобы очередь не
// росла бесконечно, если вызывающий не забирает результаты.
inline constexpr std::size_t kMaxCompletions = 512;

// Результат успешно завершённой работы. material/item снимаются с тайла и
// назначения ДО изменения мира (clear_tile обнуляет Tile::material), поэтому
// вызывающий может выдать ресурсы без потерь. item == kInvalidDef (0) —
// работа не выдаёт предмет.
struct WorkCompletion {
  JobId job = 0;
  DesignationKind kind = DesignationKind::Dig;
  Vec3i target{};
  std::uint16_t material = 0;
  DefId item = kInvalidDef;
};

// Очередь назначений поверх JobBoard. Job содержит только kind/target/
// priority/filter; материалы и прогресс — здесь, потому что контракт не даёт
// сеттера work_done (см. contract_request в отчёте).
struct Designation {
  JobId job = 0;
  DesignationKind kind = DesignationKind::Dig;
  Vec3i target{};
  BuildSpec build{};
  std::uint32_t work_total = 0;
  std::uint32_t work_done = 0;
  EntityId assignee = kNoEntity;
  DesignationState state = DesignationState::Queued;
  BlockReason blocked = BlockReason::None; // причина Blocked (0 для остальных)
  std::uint32_t unblock_ticks = 0;         // тиков до автоповтора Blocked/Unreachable
  bool reserved = false;                   // материалы постройки уже списаны со склада
  std::uint16_t material = 0;              // материал результата до очистки тайла
  DefId item = kInvalidDef;                // предмет результата (0 = нет)
};

// Ключ индекса «одна работа на (kind, target)»: координаты тайла (int16 x/y/z)
// упакованы в младшие 48 бит, вид назначения — в старшие 16. Точное 64-битное
// значение, поэтому коллизии хешей не смешивают разные тайлы.
inline std::uint64_t designation_key(DesignationKind kind, Vec3i target) noexcept {
  const std::uint64_t x = static_cast<std::uint16_t>(target.x);
  const std::uint64_t y = static_cast<std::uint16_t>(target.y);
  const std::uint64_t z = static_cast<std::uint16_t>(target.z);
  return (static_cast<std::uint64_t>(kind) << 48) | (z << 32) | (y << 16) | x;
}

// Состояние жителя, привязанного к системе работ. Живёт в системе, а не в ECS:
// M5-AI решит, какой системе отдать жителя; здесь достаточно id/позиции/работы.
struct WorkerState {
  EntityId id = kNoEntity;
  Vec3i pos{};
  JobId job = 0;
  std::uint32_t stuck_ticks = 0; // тиков подряд без смещения к цели
};

// --- маленькие пространственные утилиты ------------------------------------

inline bool same_tile(Vec3i a, Vec3i b) noexcept {
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

inline int chebyshev(Vec3i a, Vec3i b) noexcept {
  const int dx = a.x > b.x ? static_cast<int>(a.x) - static_cast<int>(b.x)
                           : static_cast<int>(b.x) - static_cast<int>(a.x);
  const int dy = a.y > b.y ? static_cast<int>(a.y) - static_cast<int>(b.y)
                           : static_cast<int>(b.y) - static_cast<int>(a.y);
  const int dz = a.z > b.z ? static_cast<int>(a.z) - static_cast<int>(b.z)
                           : static_cast<int>(b.z) - static_cast<int>(a.z);
  int best = dx > dy ? dx : dy;
  return best > dz ? best : dz;
}

// Рабочий может работать с соседнего тайла (или со своего же, если цель
// проходима); заходить внутрь стены/дерева не требуется.
inline bool at_work_spot(Vec3i pos, Vec3i target) noexcept {
  return chebyshev(pos, target) <= 1;
}

inline bool tile_empty(const Tile& tile) noexcept {
  return tile.type == kTileTypeEmpty;
}

inline bool tile_passable(const Tile& tile) noexcept {
  if (tile.type == kTileTypeWall) {
    return false;
  }
  return (tile.flags & kTileFlagBlocking) == 0;
}

// Один детерминированный шаг к цели по осям (сначала наибольшая дельта).
// Если все проходимые варианты перекрыты — остаёмся на месте. Функция не
// трогает World и не телепортирует: за один вызов ровно один тайл.
inline Vec3i step_towards(const World& world, Vec3i from, Vec3i to) noexcept {
  if (same_tile(from, to)) {
    return from;
  }
  int deltas[3] = {static_cast<int>(to.x) - static_cast<int>(from.x),
                   static_cast<int>(to.y) - static_cast<int>(from.y),
                   static_cast<int>(to.z) - static_cast<int>(from.z)};
  int axes[3] = {0, 1, 2};
  for (int i = 1; i < 3; ++i) {
    for (int j = i; j > 0; --j) {
      const int left = deltas[axes[j]] < 0 ? -deltas[axes[j]] : deltas[axes[j]];
      const int right = deltas[axes[j - 1]] < 0 ? -deltas[axes[j - 1]] : deltas[axes[j - 1]];
      if (left <= right) {
        break;
      }
      const int tmp = axes[j];
      axes[j] = axes[j - 1];
      axes[j - 1] = tmp;
    }
  }
  for (int i = 0; i < 3; ++i) {
    const int axis = axes[i];
    const int delta = deltas[axis];
    if (delta == 0) {
      continue;
    }
    Vec3i next = from;
    const std::int16_t step = static_cast<std::int16_t>(delta > 0 ? 1 : -1);
    if (axis == 0) {
      next.x = static_cast<std::int16_t>(static_cast<int>(from.x) + step);
    } else if (axis == 1) {
      next.y = static_cast<std::int16_t>(static_cast<int>(from.y) + step);
    } else {
      next.z = static_cast<std::int16_t>(static_cast<int>(from.z) + step);
    }
    if (world.in_bounds(next) && tile_passable(world.at(next))) {
      return next;
    }
  }
  return from;
}

inline JobKind job_kind_of(DesignationKind kind) noexcept {
  switch (kind) {
  case DesignationKind::Dig:
    return JobKind::Dig;
  case DesignationKind::Chop:
    return JobKind::Chop;
  case DesignationKind::Build:
    return JobKind::Build;
  case DesignationKind::Remove:
    return JobKind::Deconstruct;
  }
  return JobKind::Count;
}

inline std::uint32_t designation_work_total(DesignationKind kind) noexcept {
  switch (kind) {
  case DesignationKind::Dig:
    return kDefaultDigWork;
  case DesignationKind::Chop:
    return kDefaultChopWork;
  case DesignationKind::Build:
    return kDefaultBuildWork;
  case DesignationKind::Remove:
    return kDefaultRemoveWork;
  }
  return kDefaultDigWork;
}

} // namespace work
} // namespace nd
