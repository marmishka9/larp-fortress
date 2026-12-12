#pragma once

// ---------------------------------------------------------------------------
// src/combat/hostile_ai/facility_ai.hpp — враждебный ИИ старого объекта
// (M9-HOSTILE-AI-01).
//
// Зона: src/combat/hostile_ai/** (AGENTS.md §2). Контракты не меняются:
//   * include/contracts/core.hpp — Tick/EntityId/SignalId/Vec3i;
//   * include/contracts/industry.hpp — PowerGrid (питание) и SignalNetwork
//     (внешние сигналы питания/тревоги);
//   * include/contracts/world.hpp — тайловые координаты и kTileSize*.
//
// Модель (docs/SPEC.md §13, docs/ROADMAP.md этап 9 «старый объект с турелями
// и ИИ; отключение питания обезоруживает объект»):
//   * FacilityAI управляет ТОЛЬКО устройствами объекта: двери, турели, дроны,
//     сирена. Он не наносит урон и не двигает сущности сам: выставляет
//     намерения устройств (`locked`, `active`, `target`) и счётчик запросов
//     (`actions`). Исполнение остаётся за системами дверей/турелей/дронов;
//   * состояния: idle -> alert -> defense -> lockdown. Движение поднимает
//     тревогу (alert), подтверждённая цель переводит в defense, взлом — в
//     lockdown;
//   * сенсоры: движение (report_motion), взлом (report_hack), питание
//     (PowerGrid + set_power + узлы). Потеря питания или узла отключает
//     объект: устройства гаснут, двери разблокируются, lockdown снимается;
//   * приоритеты целей: вид цели (взломщик > тяжёлый > дрон > нарушитель),
//     затем уровень угрозы, затем расстояние; выбор детерминирован;
//   * кулдауны: турели, дроны и сирена имеют собственные таймеры в базовых
//     тиках (20 Гц). tick() вызывается 20 Гц.
//
// Ёмкости фиксированные; tick() не аллоцирует, не бросает, не блокирует.
// Владельцем PowerGrid::Impl и SignalNetwork::Impl остаётся industry; здесь
// хранятся только заимствованные handle'ы. Значения Vec3i — тайлы (не метры).
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>

#include "contracts/core.hpp"
#include "contracts/industry.hpp"
#include "contracts/world.hpp"

namespace nd {

// Ёмкости объекта. 16 устройств покрывают двери/турели/дроны/сирену с
// запасом; 16 целей — всех, кого объект видит одновременно; 8 узлов — сеть
// питания/управления. Горячий путь tick() не аллоцирует.
inline constexpr std::size_t kMaxFacilityDevices = 16;
inline constexpr std::size_t kMaxFacilityTargets = 16;
inline constexpr std::size_t kMaxFacilityNodes = 8;

inline constexpr std::size_t kFacilityDeviceKindCount = 4;
inline constexpr std::size_t kFacilityTargetKindCount = 4;

// SignalId 0 зарезервирован под «нет сигнала» (contracts/core.hpp).
inline constexpr SignalId kNoFacilitySignal = 0;

// Состояния объекта. Порядок важен для save/UI; используйте предикаты ниже,
// а не сравнения значений.
enum class FacilityState : std::uint8_t {
  Idle = 0,
  Alert = 1,
  Defense = 2,
  Lockdown = 3,
  Count = 4,
};

constexpr bool facility_alerted(FacilityState state) noexcept {
  return state == FacilityState::Alert || state == FacilityState::Defense ||
         state == FacilityState::Lockdown;
}

constexpr bool facility_engaged(FacilityState state) noexcept {
  return state == FacilityState::Defense || state == FacilityState::Lockdown;
}

// Чем управляет объект (docs/SPEC.md §13).
enum class FacilityDeviceKind : std::uint8_t {
  Door = 0,
  Turret = 1,
  Drone = 2,
  Siren = 3,
  Count = 4,
};

// Кого видит объект. Вес вида задаёт приоритет цели.
enum class FacilityTargetKind : std::uint8_t {
  Intruder = 0, // нарушитель: низший приоритет
  Drone = 1,    // вражеский дрон
  Heavy = 2,    // тяжёлая цель / штурмовик
  Hacker = 3,   // взломщик: может отключить объект, высший приоритет
  Count = 4,
};

// Настройки поведения. Все таймеры — в базовых тиках 20 Гц.
struct FacilityConfig {
  Tick target_memory_ticks = 200;   // 10 с памяти о цели
  Tick alert_confirm_ticks = 10;    // 0.5 с от тревоги до defense
  Tick calm_down_ticks = 100;       // 5 с без целей до idle
  Tick turret_cooldown_ticks = 4;   // 0.2 с между выстрелами турели
  Tick drone_cooldown_ticks = 200;  // 10 с между запусками дрона
  Tick drone_mission_ticks = 400;   // 20 с полёта дрона
  Tick siren_pulse_ticks = 20;      // 1 с между импульсами сирены
  float turret_range_tiles = 24.0f; // дальность турели в тайлах
};

// Одно устройство объекта. `actions` — счётчик выданных намерений
// (выстрел/запуск дрона/импульс сирены); сам FacilityAI урон не наносит.
struct FacilityDevice {
  FacilityDeviceKind kind = FacilityDeviceKind::Door;
  EntityId entity = kNoEntity;
  Vec3i pos{};
  EntityId node = kNoEntity; // узел питания/управления; kNoEntity = всегда online
  float demand_w = 0.0f;     // потребление для PowerGrid::available_at
  bool installed = false;

  // Результат последнего tick().
  bool powered = false; // узел online и питание есть
  bool active = false;  // дверь под управлением / турель включена / дрон в полёте / сирена воет
  bool locked = false;  // дверь заперта
  EntityId target = kNoEntity;
  Tick cooldown = 0;
  Tick mission = 0; // остаток миссии дрона
  std::uint32_t actions = 0;
  Tick last_action_tick = 0;
};

// Цель, известная объекту. `confirmed` отличает тревогу от подтверждённого
// боевого контакта: движение создаёт unconfirmed-цель, взлом — confirmed.
struct FacilityTarget {
  EntityId entity = kNoEntity;
  Vec3i pos{};
  FacilityTargetKind kind = FacilityTargetKind::Intruder;
  std::uint8_t threat = 1;
  Tick last_seen = 0;
  bool confirmed = false;
  bool active = false;
};

// Враждебный ИИ одного старого объекта. Один экземпляр — одно состояние
// объекта; глобальных переменных нет. Копирование допустимо (значение), но
// PowerGrid/SignalNetwork остаются заимствованными handle'ами.
class FacilityAI {
public:
  FacilityAI() noexcept = default;

  void configure(const FacilityConfig& config) noexcept;

  const FacilityConfig& config() const noexcept {
    return config_;
  }

  // --- питание и узлы ------------------------------------------------------
  // Заимствованный handle энергосети industry. `available_at()` проверяется
  // для ядра и каждого устройства; состояние сети не копируется.
  void attach_power(PowerGrid grid) noexcept;
  void detach_power() noexcept;
  bool has_power_grid() const noexcept {
    return has_grid_;
  }

  // Ручной мастер-выключатель (используется, если сеть не подключена, и в
  // тестах). false отключает объект независимо от узлов.
  void set_power(bool on) noexcept;
  bool power_switch() const noexcept {
    return power_switch_;
  }

  // Узел питания/управления. По умолчанию незарегистрированный узел online.
  bool set_node_online(EntityId node, bool online) noexcept;
  bool node_online(EntityId node) const noexcept;

  // Ядро объекта: узел, позиция и потребление. Потеря ядра отключает весь
  // объект (не только отдельное устройство).
  void set_core(EntityId node, Vec3i pos, float demand_w) noexcept;
  EntityId core_node() const noexcept {
    return core_node_;
  }

  // --- внешние сигналы -----------------------------------------------------
  // Заимствованная сеть сигналов industry. Имена интернируются здесь (не в
  // tick()), значения пишутся каждый тик: facility.alert/lockdown/power.
  // facility.power_cut != 0 снаружи означает «питание снято».
  void attach_signals(SignalNetwork network);
  void detach_signals() noexcept;
  bool has_signals() const noexcept {
    return has_signals_;
  }

  // --- устройства ----------------------------------------------------------
  // `demand_w < 0` => потребление по умолчанию для вида устройства.
  bool add_device(FacilityDeviceKind kind, EntityId entity, Vec3i pos, EntityId node = kNoEntity,
                  float demand_w = -1.0f) noexcept;
  void clear_devices() noexcept;
  std::size_t device_count() const noexcept;
  const FacilityDevice* device_at(std::size_t index) const noexcept;
  const FacilityDevice* find_device(EntityId entity) const noexcept;

  // --- сенсоры -------------------------------------------------------------
  // Общая запись цели. Повторный отчёт по той же сущности обновляет позицию,
  // угрозу и время последнего контакта. `confirmed` = боевой контакт.
  bool report_target(EntityId entity, Vec3i pos, FacilityTargetKind kind, std::uint8_t threat = 1,
                     bool confirmed = false) noexcept;
  // Сенсор движения: unconfirmed-нарушитель. Без entity схожие отчёты
  // сливаются в радиусе kMotionMergeTiles.
  bool report_motion(Vec3i pos, EntityId entity = kNoEntity) noexcept;
  // Сенсор взлома: confirmed-взломщик, переводит объект в lockdown.
  bool report_hack(EntityId entity, Vec3i pos = {}) noexcept;
  void clear_targets() noexcept;
  std::size_t target_count() const noexcept;
  const FacilityTarget* target_at(std::size_t index) const noexcept;

  // --- решение -------------------------------------------------------------
  // Чистая функция приоритета: вид * kThreatKindScale + угроза *
  // kThreatScale - расстояние от `from` (тайлы, манхэттен, с потолком).
  static std::int32_t target_priority(const FacilityTarget& target, Vec3i from) noexcept;
  const FacilityTarget* best_target() const noexcept;
  const FacilityTarget* best_target_in_range(Vec3i from) const noexcept;
  bool in_range(Vec3i from, Vec3i to) const noexcept;

  // --- тик -----------------------------------------------------------------
  // Один базовый тик 20 Гц. Сначала питание и память целей, затем состояние,
  // затем устройства. Не блокирует, не аллоцирует, не бросает.
  void tick() noexcept;

  // --- чтение --------------------------------------------------------------
  FacilityState state() const noexcept {
    return state_;
  }
  bool disabled() const noexcept {
    return disabled_;
  }
  bool powered() const noexcept {
    return powered_;
  }
  Tick tick_count() const noexcept {
    return tick_;
  }
  Tick state_since() const noexcept {
    return state_since_tick_;
  }
  Tick last_target_tick() const noexcept {
    return last_target_tick_;
  }

private:
  struct NodeState {
    EntityId entity = kNoEntity;
    bool online = true;
    bool used = false;
  };

  static float default_demand(FacilityDeviceKind kind) noexcept;

  bool core_powered() const noexcept;
  bool device_powered(const FacilityDevice& device) const noexcept;

  void enter_state(FacilityState next) noexcept;
  void expire_targets() noexcept;
  void update_state() noexcept;
  void update_devices() noexcept;
  void shutdown_devices() noexcept;
  void publish_signals(bool power_ok) noexcept;

  std::size_t free_device_slot() const noexcept;
  std::size_t free_target_slot() const noexcept;
  std::size_t free_node_slot() const noexcept;
  static bool within_tiles(Vec3i a, Vec3i b, float radius) noexcept;

  FacilityConfig config_{};

  std::array<FacilityDevice, kMaxFacilityDevices> devices_{};
  std::array<FacilityTarget, kMaxFacilityTargets> targets_{};
  std::array<NodeState, kMaxFacilityNodes> nodes_{};

  // Питание.
  PowerGrid grid_{};
  bool has_grid_ = false;
  bool power_switch_ = true;
  bool powered_ = true;

  EntityId core_node_ = kNoEntity;
  Vec3i core_pos_{};
  float core_demand_w_ = 50.0f;

  // Сигналы.
  SignalNetwork signals_{};
  bool has_signals_ = false;
  SignalId signal_alert_ = kNoFacilitySignal;
  SignalId signal_lockdown_ = kNoFacilitySignal;
  SignalId signal_power_ = kNoFacilitySignal;
  SignalId signal_power_cut_ = kNoFacilitySignal;

  FacilityState state_ = FacilityState::Idle;
  bool disabled_ = false;

  Tick tick_ = 0;
  Tick state_since_tick_ = 0;
  Tick last_target_tick_ = 0;
};

} // namespace nd
