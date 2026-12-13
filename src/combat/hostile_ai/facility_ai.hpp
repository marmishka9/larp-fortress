#pragma once

// ---------------------------------------------------------------------------
// src/combat/hostile_ai/facility_ai.hpp — враждебный ИИ старого объекта
// (M9-HOSTILE-AI-01).
//
// Зона: src/combat/hostile_ai/** (AGENTS.md §2). Контракты не меняются:
//   * include/contracts/core.hpp — Tick/EntityId/SignalId/Vec3i;
//   * include/contracts/industry.hpp — PowerGrid (питание) и SignalNetwork
//     (внешние сигналы питания/тревоги);
//   * include/contracts/world.hpp — тайловые координаты и kTileSize*;
//   * include/contracts/combat.hpp — SquadOrder (приказы группы, M7-HOSTILE-02).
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
// M7-HOSTILE-02 расширяет модель тактикой:
//   * укрытия — статические точки объекта (`FacilityCoverPoint`, 0..1). Каждое
//     устройство на тике привязывается к лучшей точке в радиусе
//     `cover_radius_tiles`; `incoming_hit_factor()` даёт множитель шанса
//     попадания по устройству (1 - защита укрытия, зажато в 0.02..0.98 из
//     docs/SPEC.md §12.2). Значение совместимо с `BallisticTarget::cover` из
//     баллистики (M7-BALLISTICS-01): владелец вызывает сам, ИИ урон не считает;
//   * фокус огня — при defense/lockdown стрелки объекта бьют по одной цели
//     (`focus_target()`). Автовыбор пересматривается раз в
//     `focus_refresh_ticks`, чтобы турели не дёргались между равными целями;
//     `set_focus_target()` задаёт ручной фокус (координация извне);
//   * отступление — потеря устройства (`report_device_lost`) приближает
//     гарнизон к порогу `retreat_loss_limit`. При достижении порога объект
//     входит в `FacilityState::Retreat`: огонь прекращается, двери
//     разблокируются (свои уходят), дроны садятся. Через
//     `retreat_hold_ticks` без новых потерь объект возвращается в строй;
//   * координация группы — `set_order(SquadOrder)` принимает контрактные
//     приказы combat.hpp: FocusFire включает фокус, Cover разрешает огонь
//     только из укрытия, Retreat включает отступление; остальные приказы
//     оставляют обычное поведение;
//   * детерминизм — ни RNG, ни хеш-таблиц: решения идут по фиксированным
//     массивам, ничьи разрешаются индексом слота, `digest()` даёт
//     воспроизводимый отпечаток состояния для тестов и сохранений.
//
// Ёмкости фиксированные; tick() не аллоцирует, не бросает, не блокирует.
// Владельцем PowerGrid::Impl и SignalNetwork::Impl остаётся industry; здесь
// хранятся только заимствованные handle'ы. Значения Vec3i — тайлы (не метры).
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>

#include "contracts/combat.hpp"
#include "contracts/core.hpp"
#include "contracts/industry.hpp"
#include "contracts/world.hpp"

namespace nd {

// Ёмкости объекта. 16 устройств покрывают двери/турели/дроны/сирену с
// запасом; 16 целей — всех, кого объект видит одновременно; 8 узлов — сеть
// питания/управления; 16 точек укрытия — позиции за баррикадами/стенами.
// Горячий путь tick() не аллоцирует.
inline constexpr std::size_t kMaxFacilityDevices = 16;
inline constexpr std::size_t kMaxFacilityTargets = 16;
inline constexpr std::size_t kMaxFacilityNodes = 8;
inline constexpr std::size_t kMaxFacilityCoverPoints = 16;

// Индекс «устройство вне укрытия».
inline constexpr std::uint8_t kNoFacilityCover = 0xFF;

inline constexpr std::size_t kFacilityDeviceKindCount = 4;
inline constexpr std::size_t kFacilityTargetKindCount = 4;

// SignalId 0 зарезервирован под «нет сигнала» (contracts/core.hpp).
inline constexpr SignalId kNoFacilitySignal = 0;

// Состояния объекта. Порядок важен для save/UI; используйте предикаты ниже,
// а не сравнения значений. Retreat добавлен в конец, чтобы значения 0..3 не
// сдвинулись (совместимость сохранений).
enum class FacilityState : std::uint8_t {
  Idle = 0,
  Alert = 1,
  Defense = 2,
  Lockdown = 3,
  Retreat = 4,
  Count = 5,
};

constexpr bool facility_alerted(FacilityState state) noexcept {
  return state == FacilityState::Alert || state == FacilityState::Defense ||
         state == FacilityState::Lockdown;
}

constexpr bool facility_engaged(FacilityState state) noexcept {
  return state == FacilityState::Defense || state == FacilityState::Lockdown;
}

// Отступление: объект жив, но не воюет — устройства обесточены по управлению,
// двери разблокированы, дроны возвращены.
constexpr bool facility_retreating(FacilityState state) noexcept {
  return state == FacilityState::Retreat;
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

  // M7-HOSTILE-02.
  bool focus_fire = true;              // сосредоточенный огонь по одной цели
  Tick focus_refresh_ticks = 10;       // 0.5 с между пересмотрами фокуса
  float cover_radius_tiles = 1.5f;     // радиус привязки укрытия к устройству
  std::uint8_t retreat_loss_limit = 2; // потерянных устройств до отступления
  Tick retreat_hold_ticks = 300;       // 15 с в отступлении без новых потерь
};

// Точка укрытия объекта: баррикада, угол стены, мешок с песком.
// `protection` 0..1 — насколько позиция защищает от огня (0 = открыто).
struct FacilityCoverPoint {
  Vec3i pos{};
  float protection = 0.0f;
  bool registered = false;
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

  // Укрытие, к которому устройство привязано на последнем tick().
  // `kNoFacilityCover` — открытая позиция; `cover_protection` 0..1.
  std::uint8_t cover = kNoFacilityCover;
  float cover_protection = 0.0f;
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
  // tick()), значения пишутся каждый тик: facility.alert/lockdown/retreat/power.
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

  // Уничтожение устройства: слот освобождается, потеря считается. Достигнув
  // `retreat_loss_limit`, объект уходит в отступление (FacilityState::Retreat).
  bool report_device_lost(EntityId entity) noexcept;
  std::uint8_t losses() const noexcept {
    return losses_;
  }

  // --- укрытия -------------------------------------------------------------
  // Статическая точка укрытия; `protection` зажимается в 0..1 (NaN => 0).
  // Возвращает false, когда слотов нет. Точки не двигаются: их ставит
  // level/content, ИИ только привязывает к ним устройства.
  bool add_cover_point(Vec3i pos, float protection) noexcept;
  void clear_cover_points() noexcept;
  std::size_t cover_point_count() const noexcept;
  const FacilityCoverPoint* cover_point_at(std::size_t index) const noexcept;
  // Лучшая защита среди точек в радиусе cover_radius_tiles от `pos` (0..1).
  float cover_protection_at(Vec3i pos) const noexcept;
  // Множитель шанса попадания по устройству: 1 - защита укрытия, зажатый в
  // 0.02..0.98 (docs/SPEC.md §12.2). Для неизвестного устройства — 1.
  float incoming_hit_factor(EntityId device) const noexcept;

  // --- фокус огня и координация -------------------------------------------
  // Текущая цель сосредоточенного огня (kNoEntity = нет фокуса).
  EntityId focus_target() const noexcept {
    return focus_target_;
  }
  // Ручной фокус: держится, пока цель активна. kNoEntity возвращает автовыбор.
  bool set_focus_target(EntityId target) noexcept;
  // Контрактный приказ группы (combat.hpp SquadOrder). FocusFire включает
  // фокус, Cover разрешает огонь только из укрытия, Retreat уводит объект в
  // отступление; Hold/Move/Guard/Attack оставляют обычное поведение.
  bool set_order(SquadOrder order) noexcept;
  SquadOrder order() const noexcept {
    return order_;
  }
  bool hold_fire_for_cover() const noexcept {
    return order_ == SquadOrder::Cover;
  }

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
  // затем фокус огня (координация) и устройства. Укрытие устройства
  // пересчитывается перед его решением. Не блокирует, не аллоцирует, не бросает.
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
  // Детерминированный отпечаток состояния (FNV-1a по целочисленным полям и
  // квантованному укрытию). Две одинаково настроенные машины после одинаковых
  // тиков дают одинаковый digest — это и есть проверка детерминизма.
  std::uint64_t digest() const noexcept;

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
  void update_focus() noexcept;
  void update_devices() noexcept;
  void shutdown_devices() noexcept;
  void publish_signals(bool power_ok) noexcept;

  std::size_t free_device_slot() const noexcept;
  std::size_t free_target_slot() const noexcept;
  std::size_t free_node_slot() const noexcept;
  std::size_t free_cover_slot() const noexcept;
  static bool within_tiles(Vec3i a, Vec3i b, float radius) noexcept;

  const FacilityTarget* find_active_target(EntityId entity) const noexcept;
  const FacilityTarget* choose_fire_target(Vec3i from) const noexcept;
  bool fire_allowed(const FacilityDevice& device) const noexcept;

  FacilityConfig config_{};

  std::array<FacilityDevice, kMaxFacilityDevices> devices_{};
  std::array<FacilityTarget, kMaxFacilityTargets> targets_{};
  std::array<NodeState, kMaxFacilityNodes> nodes_{};
  std::array<FacilityCoverPoint, kMaxFacilityCoverPoints> cover_points_{};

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
  SignalId signal_retreat_ = kNoFacilitySignal;

  FacilityState state_ = FacilityState::Idle;
  bool disabled_ = false;

  // Тактика.
  SquadOrder order_ = SquadOrder::Guard;
  EntityId focus_target_ = kNoEntity;
  bool manual_focus_ = false;
  Tick last_focus_tick_ = 0;
  std::uint8_t losses_ = 0;

  Tick tick_ = 0;
  Tick state_since_tick_ = 0;
  Tick last_target_tick_ = 0;
};

} // namespace nd
