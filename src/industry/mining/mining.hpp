#pragma once

// ---------------------------------------------------------------------------
// src/industry/mining/mining.hpp — автоматическая добыча (M6-MINING-01).
//
// Зона: src/industry/mining/** (AGENTS.md §2). Контракт:
// include/contracts/world.hpp (Tile/World) и include/contracts/data.hpp
// (ItemStack); include/contracts/industry.hpp не меняется.
//
// Модель (docs/SPEC.md §10.2, «Добыча»):
//   * машина ставится на тайл и читает его тип ресурса из `Tile`:
//       - жидкость в тайле (`liquid != 0`, `liquid_level > 0`) — вода или
//         нефть (нефть распознаётся по `MiningSpec::oil_fluid`);
//       - твёрдый материал (`material != 0`) — руда или уголь (уголь
//         распознаётся по `MiningSpec::coal_material`).
//     Список материалов/жидкостей живёт в data, поэтому классификация
//     параметризована DefId, а не «зашитыми» числовыми значениями;
//   * `MiningKind` задаёт, что машина умеет: буровая и проходческий комбайн —
//     твёрдые жилы; нефтекачка — нефть; насос — вода. Несовпадение ресурса и
//     машины = idle (ресурс не трогается);
//   * твёрдая жила имеет запас `vein_reserve` единиц (state-поле), который
//     уменьшается по мере добычи. Когда запас исчерпан, `Tile::material`
//     обнуляется и чанк помечается dirty: жила видимо истощена;
//   * жидкостный пласт хранится в `Tile::liquid_level` (0..7). Каждый уровень
//     считается за `kLitresPerLevel` литров; по мере откачки уровень
//     уменьшается, на нуле `Tile::liquid`/`liquid_level` обнуляются;
//   * твёрдые ресурсы идут `ItemStack` (целые единицы), жидкости — литрами.
//     Готовый выход копится в state (`pending_items`/`pending_litres`) и
//     забирается через `take_*_output`; сумма «выход + запас» равна исходному
//     запасу, поэтому нет ни потерь, ни дублей;
//   * энергия: `MiningSpec::power_draw_w`; при `powered == false` и ненулевом
//     потреблении машина в состоянии 2 (blocked) и не добывает. Учёт мощности
//     по приоритетам — зона power (M6-POWER-01), mining только сообщает
//     `power_draw_w` и принимает флаг питания;
//   * частота: твёрдые жилы — каждый тик 20 Гц, жидкости — шаги ровно 10 Гц
//     (накопитель внутри системы), как требует задача.
//
// Состояния `MiningState::state` совпадают по смыслу с контрактным
// `Machine::state`: 0 idle, 1 working, 2 blocked.
//
// Владение: `MiningSystem` владеет машинами и заимствует `World` (указатель
// должен жить дольше системы). `Tile` меняется только через `World::at` и
// `World::mark_dirty`; TileGrid API и контракты не трогаются.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/world.hpp"

namespace nd {
namespace mining {

// --- Константы модели ------------------------------------------------------

inline constexpr float kTickSeconds = 1.0f / 20.0f; // 20 Гц — база
inline constexpr float kFluidTickSeconds = 0.1f;    // 10 Гц — жидкости
inline constexpr float kLitresPerLevel = 100.0f;    // 1 уровень пласта, л
inline constexpr float kProgressEps = 1e-4f;        // допуск сравнения
inline constexpr float kLitresEps = 1e-3f;          // «пустой» пласт
inline constexpr std::uint8_t kStateIdle = 0;
inline constexpr std::uint8_t kStateWorking = 1;
inline constexpr std::uint8_t kStateBlocked = 2;

enum class MiningKind : std::uint8_t {
  Drill = 0,      // буровая установка: руда/уголь
  Roadheader = 1, // проходческий комбайн: руда/уголь
  OilDerrick = 2, // нефтекачка: только нефть
  Pump = 3,       // насос: только вода
};

enum class MiningResource : std::uint8_t {
  None = 0,
  Ore = 1,
  Coal = 2,
  Water = 3,
  Oil = 4,
};

constexpr bool is_fluid_resource(MiningResource resource) noexcept {
  return resource == MiningResource::Water || resource == MiningResource::Oil;
}

constexpr bool is_solid_resource(MiningResource resource) noexcept {
  return resource == MiningResource::Ore || resource == MiningResource::Coal;
}

// Что умеет машина данного вида.
constexpr bool can_extract(MiningKind kind, MiningResource resource) noexcept {
  switch (resource) {
  case MiningResource::Ore:
  case MiningResource::Coal:
    return kind == MiningKind::Drill || kind == MiningKind::Roadheader;
  case MiningResource::Water:
    return kind == MiningKind::Pump;
  case MiningResource::Oil:
    return kind == MiningKind::OilDerrick;
  case MiningResource::None:
    break;
  }
  return false;
}

// Классификация тайла без обращения к Registry:
//   * есть жидкость -> Oil, если совпал `oil_fluid`, иначе Water;
//   * иначе есть материал -> Coal, если совпал `coal_material`, иначе Ore;
//   * иначе None. `0` в параметрах = «такого ресурса нет» (не распознаём).
MiningResource resource_in_tile(const Tile& tile, DefId coal_material, DefId oil_fluid) noexcept;

// --- Параметры и состояние одной машины ------------------------------------

struct MiningSpec {
  MiningKind kind = MiningKind::Drill;

  // Выход твёрдой жилы. `coal_item` используется, когда тайл распознан как
  // уголь; иначе (и при coal_item == 0) — `ore_item`.
  DefId ore_item = 0;
  DefId coal_item = 0;
  DefId output_material = 0; // материал производимого ItemStack; 0 = по тайлу

  // Подсказки классификации тайла (см. resource_in_tile).
  DefId coal_material = 0; // material id, считающийся углём; 0 = нет
  DefId oil_fluid = 0;     // liquid id, считающийся нефтью; 0 = нет
  // Явный id производимой жидкости; 0 = жидкость берётся из тайла.
  DefId output_fluid = 0;

  float solid_rate_per_s = 1.0f;    // целых единиц руды/угля в секунду
  float fluid_rate_l_per_s = 10.0f; // литров в секунду
  std::uint32_t vein_reserve = 64;  // запас твёрдой жилы в свежем тайле

  float power_draw_w = 100.0f; // потребление; 0 = пассивная машина
  float heat_w = 0.0f;         // выделяемое тепло (учёт — зона temperature)
  float noise = 0.0f;          // шум (учёт — зона sim/AI)
  std::uint8_t priority = 3;   // 1 (высший) .. 5 (низший), для power
};

struct MiningState {
  Vec3i pos{};
  MiningResource resource = MiningResource::None;

  bool enabled = true;             // выключатель игрока/логики
  bool powered = true;             // есть ли питание (ставит зона power)
  bool exhausted = false;          // жила/пласт выработаны
  std::uint8_t state = kStateIdle; // 0 idle, 1 working, 2 blocked

  // Твёрдая жила.
  DefId item_def = 0;                // что производим (ore_item/coal_item)
  std::uint32_t remaining_units = 0; // остаток запаса
  float solid_fraction = 0.0f;       // дробный прогресс до следующей единицы
  std::uint32_t pending_items = 0;   // готово к выдаче (целых единиц)
  std::uint64_t produced_items = 0;  // всего добыто единиц

  // Жидкий пласт.
  DefId fluid_def = 0;           // что производим (id жидкости)
  float remaining_litres = 0.0f; // остаток в пласте
  float pending_litres = 0.0f;   // готово к выдаче
  float produced_litres = 0.0f;  // всего добыто литров
};

// --- Система ---------------------------------------------------------------

class MiningSystem {
public:
  struct Machine {
    MiningSpec spec;
    MiningState state;
  };

  struct Stats {
    std::uint32_t machines = 0;
    std::uint32_t working = 0;
    std::uint32_t idle = 0;
    std::uint32_t blocked = 0;
    std::uint32_t exhausted = 0;
    std::uint64_t produced_items = 0;
    float produced_litres = 0.0f;
    float power_draw_w = 0.0f;
    float heat_w = 0.0f;
    float noise = 0.0f;
    std::uint64_t ticks = 0;
  };

  MiningSystem() = default;
  explicit MiningSystem(World& world) noexcept : world_(&world) {}

  // Заимствует мир (должен жить дольше системы).
  void set_world(World& world) noexcept {
    world_ = &world;
  }

  // Добавляет машину в точке `pos`; запас жилы/пласта считывается из тайла.
  // Возвращает индекс. Если мир не задан — машина сразу exhausted.
  std::uint32_t add_machine(Vec3i pos, const MiningSpec& spec);

  std::size_t machine_count() const noexcept {
    return machines_.size();
  }
  Machine* machine(std::uint32_t index) noexcept;
  const Machine* machine(std::uint32_t index) const noexcept;

  // Включение/питание. Возвращает false для индекса вне диапазона.
  bool set_enabled(std::uint32_t index, bool enabled) noexcept;
  bool set_powered(std::uint32_t index, bool powered) noexcept;

  // Выдача готового выхода. false — нечего выдавать.
  // ItemStack.count ограничен 255; остаток остаётся в pending_items.
  bool take_item_output(std::uint32_t index, ItemStack& out) noexcept;
  bool take_fluid_output(std::uint32_t index, float& litres, DefId& fluid) noexcept;

  // Тик: твёрдые жилы — 20 Гц, жидкости — ровно 10 Гц.
  void tick(float dt_seconds = kTickSeconds);

  const Stats& stats() const noexcept {
    return stats_;
  }

private:
  bool valid(std::uint32_t index) const noexcept {
    return index < machines_.size();
  }

  void seed(Machine& machine) const;
  void validate(Machine& machine) const;
  void extract_solid(Machine& machine, float dt_seconds);
  void extract_fluid(Machine& machine, float dt_seconds);
  void finish_solid(Machine& machine) const;
  void finish_fluid(Machine& machine) const;
  void recompute_stats();

  World* world_ = nullptr;
  std::vector<Machine> machines_;
  float fluid_accumulator_ = 0.0f;
  std::uint64_t ticks_ = 0;
  Stats stats_{};
};

} // namespace mining
} // namespace nd
