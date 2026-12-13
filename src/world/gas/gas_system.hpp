#pragma once

// ---------------------------------------------------------------------------
// src/world/gas/gas_system.hpp — газы, вентиляция и утечки на тайлах (M9-GAS-02).
//
// Зона: src/world/gas/** (AGENTS.md §2). Заголовок внутренний: контракт
// world.hpp описывает только Tile/Chunk/World, поэтому `GasSystem` — API
// модуля world, а не контракт. Сим и его системы получают результат через
// `events()` и сами переопубликовывают его в EventBus (EventId — зона core).
//
// Модель (docs/SPEC.md §16, docs/PERFORMANCE.md §2 «Температура и газ», 2 мс):
//   * шаг 1 Гц (SystemRate::Hz1); update() копит dt и запускает ровно шаги по
//     options().tick_seconds (по умолчанию 1 с), tick() — один шаг;
//   * активное множество — только тайлы с газом; спящих нет, шаг стоит
//     O(активных тайлов * 6 соседей * присутствующих типов газа);
//   * типов газа на тайл — до kGasMaxTypes, каждый 0..255, сумма по типам на
//     тайле тоже ограничена 255 (Tile::gas_conc — доминирующий газ, его
//     система зеркалит в тайл после каждого шага, чтобы сейв и оверлей
//     видели то же, что симуляция);
//   * диффузия по 6-соседству переносит часть разницы концентраций целыми
//     единицами и консервативна: сколько ушло от тайла, столько пришло
//     соседу. Разница в 1 единицу не переносится — в пределах кванта
//     хранения это «поровну»; поэтому в вытянутой комнате может остаться
//     след не больше 1 единицы на тайл;
//   * стены (`kGasTileFlagBlocking`) непроницаемы: газ в них не входит и из
//     них не выходит, поэтому замкнутая комната держит газ;
//   * источники (`add_source`) добавляют rate единиц на тайл за шаг и могут
//     исчерпаться по счётчику шагов; вентиляция (`set_vent`) — сток: вытягивает
//     до extract единиц за шаг из своего тайла;
//   * утечка (`add_leak`) — распределённый приток из трубы/ёмкости: rate
//     делится поровну между самим тайлом (если он проходим) и проходимыми
//     соседями, поэтому труба внутри стены тоже травит газ в комнату.
//     Утечка, у которой нет ни одного проходимого приёмника, не добавляет газ;
//   * масса учитывается целыми единицами: injected (emit + источники + утечки)
//     минус extracted (вентиляция) минус discarded (газ, потерянный при смене
//     размера мира) равен сумме концентраций. Диффузия только переносит
//     единицы между тайлами, поэтому баланс точный (`mass_error() == 0`);
//   * взрывоопасная смесь: газ с ignition_k/explosive и концентрацией выше
//     порога рядом с источником огня (температура тайла или соседа не ниже
//     ignition_k) порождает событие Explosive ОДИН раз; сам взрыв выполняет
//     модуль fire — газ только сообщает о hazard;
//   * токсичный или удушающий газ выше порога порождает событие Hazard так же
//     однократно (флаг сбрасывается, когда концентрация ушла ниже порога).
//
// Свойства газа берутся из GasDef через set_registry() (ignition_k, toxicity,
// asphyxiant) либо задаются явно set_gas(); явные значения перекрывают вывод
// из дефа, как у MaterialFireProps в огне. ГСЧ не нужен: шаг детерминирован.
//
// Память: индекс «тайл -> ячейка» — плотный int32 по размеру сетки (как у
// огня: 4 байта на тайл), ячейки — компактный вектор под активные тайлы.
// После прогрева шаг не аллоцирует.
//
// Сборка: cmake --build build/tasks/M9-GAS-02 --target world_gas
// Тесты:  ctest --test-dir build/tasks/M9-GAS-02 -R world_gas
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/world.hpp"

namespace nd {

// Один шаг автомата газа — 1 с (SystemRate::Hz1 = 20 базовых тиков 20 Гц).
inline constexpr float kGasTickSeconds = 1.0f;

// Максимум шагов за один update(): защита от «спирали» на огромном dt
// (пауза, отладчик, загрузка). Остаток dt сбрасывается.
inline constexpr int kGasMaxStepsPerUpdate = 8;

// Сколько разных газов может быть на одном тайле. Маска ячейки — uint8,
// поэтому больше 8 слотов не поддерживается.
inline constexpr int kGasMaxTypes = 8;

// Предел концентрации одного газа в единицах Tile::gas_conc (0..255).
inline constexpr int kGasMaxConc = 255;

// Предел очереди событий между вызовами events(). Дальше события считаются в
// dropped_events(): очередь не растёт без границы, если её не читают.
inline constexpr std::size_t kGasMaxQueuedEvents = 65536;

// Бит 0 в Tile::flags — непроходимая преграда. contracts/world.hpp не
// фиксирует значения битов, поэтому модули держат одну конвенцию локально
// (path/work/combat делают так же); газ считает такие тайлы непроницаемыми.
inline constexpr std::uint16_t kGasTileFlagBlocking = 1u << 0;

// Свойства одного газа. Значения задаёт content (data/*.json) или sim.
struct GasProps {
  float diffusion = 0.25f;          // 0..1: доля разницы, уходящая соседу за шаг (до 0.5)
  float ignition_k = 0.0f;          // K; 0 = не воспламеняется и не взрывается
  bool explosive = false;           // участвует во взрывоопасной смеси
  bool toxic = false;               // опасен при вдыхании
  bool asphyxiant = false;          // вытесняет воздух
  std::uint8_t hazard_conc = 64;    // порог опасной концентрации (0 = не опасен)
  std::uint8_t explosive_conc = 96; // порог взрывоопасной смеси (0 = не опасен)
};

// Настройки автомата. Меняются между тиками, в тике только читаются.
struct GasOptions {
  float tick_seconds = kGasTickSeconds; // шаг автомата, с
  float diffusion_scale = 1.0f;         // общий множитель скорости диффузии
  std::uint8_t hazard_conc = 0;         // 0 = порог из GasProps
  std::uint8_t explosive_conc = 0;      // 0 = порог из GasProps
  std::uint8_t max_total_conc = 255;    // потолок суммы концентраций на тайле
  bool detect_hazards = true;           // выключает проверку hazard целиком
};

// Что случилось на тайле. Порядок — часть внутреннего API зоны (sim маппит
// его на свои EventId); новые значения добавлять перед Count.
enum class GasEventKind : std::uint8_t {
  Hazard = 0,    // токсичная/удушающая концентрация
  Explosive = 1, // взрывоопасная смесь рядом с источником огня
  Count = 2,
};

// Событие газа за один шаг. Владелец — GasSystem, события валидны до
// clear_events()/reset(); копируйте то, что нужно хранить дольше.
struct GasEvent {
  Vec3i pos{};
  GasEventKind kind = GasEventKind::Hazard;
  DefId gas = kInvalidDef;
  std::uint8_t conc = 0; // концентрация в момент события
};

// Автомат газа. Не копируется и не переносится: ячейки и плотный индекс
// держат внутренние указатели-индексы, а вызовы мутируют состояние.
class GasSystem {
public:
  GasSystem() = default;
  ~GasSystem() = default;
  GasSystem(const GasSystem&) = delete;
  GasSystem& operator=(const GasSystem&) = delete;
  GasSystem(GasSystem&&) = delete;
  GasSystem& operator=(GasSystem&&) = delete;

  // --- настройка -----------------------------------------------------------
  void set_options(const GasOptions& options) noexcept {
    options_ = options;
  }
  const GasOptions& options() const noexcept {
    return options_;
  }

  // Дефолты для газов, у которых не задан set_gas(): diffusion, а из GasDef —
  // ignition_k/toxicity/asphyxiant. Реестр заимствованный и должен жить
  // дольше системы.
  void set_registry(const Registry& registry);

  // Явные свойства газа. Перекрывают вывод из GasDef. false — кончились слоты.
  bool set_gas(DefId gas, const GasProps& props);

  // Вариант «прочитать»: nullptr для gas == 0. Указатель живёт до следующего
  // set_gas()/ensure нового слота (вектор слотов может вырасти).
  const GasProps* gas_props(DefId gas);

  bool has_gas(DefId gas) const noexcept;
  int gas_slots() const noexcept {
    return static_cast<int>(slot_entries_.size());
  }

  // --- источники (приток) --------------------------------------------------
  // Добавляет rate единиц газа за шаг в тайл pos. ticks == 0 — бесконечно;
  // иначе источник исчерпывается после ticks шагов. Источник в стене не
  // срабатывает (стена непроницаема).
  bool add_source(Vec3i pos, DefId gas, std::uint8_t rate, std::uint32_t ticks = 0);

  // Снимает все источники в тайле; возвращает число снятых.
  std::size_t clear_sources(Vec3i pos);
  std::size_t source_count() const noexcept {
    return sources_.size();
  }

  // --- вентиляция (сток) ---------------------------------------------------
  // extract единиц газа за шаг из тайла pos; extract == 0 снимает вентиляцию.
  bool set_vent(Vec3i pos, std::uint8_t extract);
  bool clear_vent(Vec3i pos);
  std::size_t vent_count() const noexcept {
    return vents_.size();
  }
  std::uint8_t vent_rate(Vec3i pos) const;

  // --- утечки (распределённый приток) --------------------------------------
  // rate единиц газа за шаг в проходимые приёмники вокруг pos: сам pos (если
  // не стена) и 6 соседей. Доля делится поровну, остаток получают первые
  // приёмники по порядку 6-соседства. Утечка может стоять внутри стены
  // (труба): стена сама газ не принимает, но соседние проходимые тайлы — да.
  // ticks == 0 — бесконечно; иначе утечка исчерпывается после ticks шагов.
  bool add_leak(Vec3i pos, DefId gas, std::uint8_t rate, std::uint32_t ticks = 0);

  // Снимает все утечки в тайле; возвращает число снятых.
  std::size_t clear_leaks(Vec3i pos);
  std::size_t leak_count() const noexcept {
    return leaks_.size();
  }

  // --- прямая инъекция -----------------------------------------------------
  // Разово добавляет amount единиц газа (пожар, утечка, тесты). false — вне
  // сетки, в стене, нулевая доза или тайл уже полон.
  bool emit(World& world, Vec3i pos, DefId gas, std::uint8_t amount);

  // --- запуск --------------------------------------------------------------
  // Копит dt и запускает шаги по options().tick_seconds (1 Гц по умолчанию).
  void update(World& world, float dt_seconds);

  // Один шаг автомата (детерминизм в тестах и при фиксированном шаге sim).
  void tick(World& world);

  // --- состояние -----------------------------------------------------------
  std::uint32_t active_tiles() const noexcept {
    return static_cast<std::uint32_t>(cells_.size());
  }
  bool is_active(Vec3i pos) const noexcept;

  std::uint8_t concentration(Vec3i pos, DefId gas) const noexcept;
  std::uint32_t total_concentration(Vec3i pos) const noexcept;
  std::uint64_t total_concentration() const noexcept;

  const std::vector<GasEvent>& events() const noexcept {
    return events_;
  }
  void clear_events() noexcept {
    events_.clear();
  }
  std::uint32_t dropped_events() const noexcept {
    return dropped_events_;
  }

  std::uint64_t ticks() const noexcept {
    return ticks_;
  }
  std::uint64_t emitted_units() const noexcept {
    return emitted_units_;
  }
  std::uint64_t extracted_units() const noexcept {
    return extracted_units_;
  }
  // Всё, что вошло в мир: emit() + источники + утечки.
  std::uint64_t injected_units() const noexcept {
    return injected_units_;
  }
  // Единицы, добавленные именно утечками (часть injected_units()).
  std::uint64_t leaked_units() const noexcept {
    return leaked_units_;
  }
  // Газ, потерянный при смене размера мира (часть, не ушедшая в вентиляцию).
  std::uint64_t discarded_units() const noexcept {
    return discarded_units_;
  }
  // injected - extracted - discarded - текущая сумма концентраций.
  // Для диффузии, источников и вентиляции всегда 0: модель целочисленная.
  std::int64_t mass_error() const noexcept;

  // Сбрасывает активное множество, индекс, источники, вентиляцию, события и
  // статистику. Настройки (options, свойства газов, реестр) сохраняются —
  // это «новый мир».
  void reset();

private:
  // Слот газа: DefId + разрешённые свойства. diffusion_q не нужен: доля
  // пересчитывается в начале шага (options могут меняться между тиками).
  struct GasEntry {
    DefId def = kInvalidDef;
    GasProps props{};
    std::uint16_t ignition_dk = 0;
    bool explicit_set = false;
  };

  struct GasSource {
    Vec3i pos{};
    DefId gas = kInvalidDef;
    std::uint8_t rate = 0;
    std::uint32_t ticks_left = 0; // 0 = бесконечно
    bool alive = true;
  };

  struct GasVent {
    Vec3i pos{};
    std::uint8_t extract = 0;
    bool alive = true;
  };

  struct GasLeak {
    Vec3i pos{};
    DefId gas = kInvalidDef;
    std::uint8_t rate = 0;
    std::uint32_t ticks_left = 0; // 0 = бесконечно
    bool alive = true;
  };

  // Одна ячейка активного множества. mask — какие слоты ненулевые; total —
  // кэш суммы концентраций (пересчитывать 8 слотов на каждый перенос дорого).
  struct GasCell {
    Vec3i pos{};
    std::array<std::uint8_t, kGasMaxTypes> conc{};
    std::uint8_t mask = 0;
    bool alive = true;
    bool hazard_reported = false;
    bool explosive_reported = false;
    std::uint16_t total = 0;
  };

  void resolve_entry(GasEntry& entry);
  int ensure_slot(DefId gas);
  int slot_of(DefId gas) const noexcept;

  void step_once(World& world);
  void ensure_grid(const World& world);
  bool in_grid(Vec3i p) const noexcept;
  std::size_t linear(Vec3i p) const noexcept;
  std::int32_t cell_index(Vec3i p) const noexcept;
  std::size_t ensure_cell(Vec3i pos);

  void apply_sources(World& world);
  void apply_vents(World& world);
  void apply_leaks(World& world);
  void diffuse(World& world);
  void detect_hazards(World& world);
  void sync_tiles(World& world);
  void compact();
  void compact_actors();

  bool ignition_near(World& world, Vec3i pos, std::uint16_t ignition_dk) const;
  static bool blocking(const Tile& tile) noexcept;
  static int total_of(const GasCell& cell) noexcept;
  // Единственные точки изменения концентрации: держат mask/total в согласии.
  static void add_units(GasCell& cell, int slot, int units) noexcept;
  static void take_units(GasCell& cell, int slot, int units) noexcept;
  void push_event(const GasEvent& event);

  GasOptions options_{};
  Registry registry_{};
  bool has_registry_ = false;

  // Слоты газов. slot_of_def_ — GasId -> слот (-1 = нет). Вектор растёт до
  // максимального DefId; как и у огня, это дешевле хеш-таблицы в тике.
  std::vector<GasEntry> slot_entries_;
  std::vector<std::int16_t> slot_of_def_;
  std::array<float, kGasMaxTypes> slot_scale_{};

  std::vector<GasSource> sources_;
  std::vector<GasVent> vents_;
  std::vector<GasLeak> leaks_;

  // Активное множество и плотный индекс. index_[linear(p)] == cell index + 1,
  // 0 = газа в тайле нет.
  std::vector<GasCell> cells_;
  std::vector<std::int32_t> index_;
  Vec3i size_{};

  std::vector<GasEvent> events_;
  std::uint32_t dropped_events_ = 0;

  float accumulator_ = 0.0f;
  std::uint64_t ticks_ = 0;
  std::uint64_t emitted_units_ = 0;
  std::uint64_t extracted_units_ = 0;
  std::uint64_t injected_units_ = 0;
  std::uint64_t leaked_units_ = 0;
  std::uint64_t discarded_units_ = 0;
};

} // namespace nd
