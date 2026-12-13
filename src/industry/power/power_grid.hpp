#pragma once

// ---------------------------------------------------------------------------
// src/industry/power/power_grid.hpp — энергосеть (задачи M6-POWER-01/02).
//
// Зона: src/industry/power/** (AGENTS.md §2). Контракт не меняется:
//   * nd::PowerNode / nd::PowerGrid::Impl — из include/contracts/industry.hpp.
//
// Модель (docs/SPEC.md §10.4):
//   * узел сети — генератор, аккумулятор или подстанция; узлы связываются по
//     радиусу 6 тайлов и явными кабелями (union-find по индексам узлов);
//   * связная компонента = сеть. У сети суммарная генерация, потребление,
//     заряд/разряд батарей и общий приоритетный порядок потребителей;
//   * пересчёт 4 Гц (kPowerTickSeconds = 0.25 с). Топология (радиус/кабели)
//     пересобирается только при изменении набора узлов, в тик — O(узлы +
//     потребители);
//   * при дефиците мощность выдаётся потребителям по приоритету 1..5: пока
//     хватает — полностью, затем частично, низший приоритет отключается.
//     Частично обслуженный потребитель считается обесточенным (brownout);
//   * батареи заряжаются из профицита генерации и разряжаются в дефицит,
//     ограничены max_charge_w/max_discharge_w и запасом charge_j; фактический
//     заряд пишется обратно в компонент nd::PowerNode;
//   * M6-POWER-02: генератору можно задать суточный профиль (Constant/Solar/
//     Wind). Solar-фактор равен 0 вне [kSolarSunriseHours, kSolarSunsetHours)
//     и синусу внутри; Wind не обнуляется ночью. Профиль — внутренний API,
//     контрактный nd::PowerNode не меняется.
//
// Владение: состояние сети живёт в PowerGrid::Impl (или в PowerSystem).
// Контрактный PowerGrid хранит только заимствованный Impl* и не освобождает
// его. Узлы читаются/пишутся через entt::registry, переданный в Impl.
//
// Внутренний API (add_consumer/add_cable/...) — модульный, не контракт: его
// используют PowerSystem и тесты зоны.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "contracts/industry.hpp"

namespace nd {

// docs/SPEC.md §10.4: узлы соединяются в сеть по радиусу 6 тайлов.
inline constexpr float kPowerLinkRadiusTiles = 6.0f;
inline constexpr float kPowerLinkRadiusSq = kPowerLinkRadiusTiles * kPowerLinkRadiusTiles;

// 4 Гц — частота пересчёта энергосети (contracts/core.hpp SystemRate::Hz4).
inline constexpr float kPowerTickSeconds = 0.25f;
inline constexpr std::uint8_t kPowerPriorityCount = 5;

inline constexpr std::uint32_t kInvalidPowerNetwork = 0xFFFFFFFFu;

// Суточный профиль генератора (M6-POWER-02). Контрактный PowerNode его не
// хранит, поэтому профиль задаётся внутренним API PowerGrid::Impl
// (set_generator_profile) и PowerSystem. По умолчанию Constant, чтобы
// поведение M6-POWER-01 не менялось.
enum class GeneratorProfile : std::uint8_t {
  Constant = 0, // дизель/газ и т.п.: выдаёт max_discharge_w всё время суток
  Solar = 1,    // солнце: 0 ночью, синус между восходом и закатом
  Wind = 2,     // ветер: суточный цикл, ночью не ноль
};

// Окно солнечной генерации (часы суток). Вне [sunrise, sunset) фактор = 0.
inline constexpr float kSolarSunriseHours = 6.0f;
inline constexpr float kSolarSunsetHours = 18.0f;

// Перевод часа суток в фактор генерации [0, 1]. `hour` нормализуется в [0,24).
float solar_generation_factor(float hour) noexcept;
float wind_generation_factor(float hour) noexcept;
float generation_factor(GeneratorProfile profile, float hour) noexcept;

// Один потребитель, привязанный к сети по позиции. `served_w` < `demand_w`
// означает brownout; `powered` — полностью обслужен.
struct PowerConsumerInfo {
  EntityId entity = kNoEntity;
  Vec3i pos{};
  float demand_w = 0.0f;
  float served_w = 0.0f;
  std::uint8_t priority = 3; // 1 (высший) .. 5 (низший)
  std::uint32_t network = kInvalidPowerNetwork;
  bool powered = false;
};

// Состояние одной связной сети после последнего пересчёта.
struct PowerNetworkStat {
  float generation_w = 0.0f;         // сумма max_discharge_w генераторов
  float demand_w = 0.0f;             // суммарная заявка потребителей
  float served_w = 0.0f;             // фактически выдано
  float charge_w = 0.0f;             // мощность заряда батарей
  float discharge_w = 0.0f;          // мощность разряда батарей
  float charge_capacity_w = 0.0f;    // лимит входа батарей с учётом заряда
  float discharge_capacity_w = 0.0f; // лимит выхода батарей с учётом заряда
  float headroom_w = 0.0f;           // свободная мощность для нового узла
  float battery_charge_j = 0.0f;
  float battery_capacity_j = 0.0f;
  std::uint32_t node_count = 0;
  std::uint32_t brownout_consumers = 0;
};

// Определение непрозрачного состояния контракта. Живёт в зоне industry/power.
struct PowerGrid::Impl {
  struct Node {
    EntityId entity = kNoEntity;
    PowerNodeKind kind = PowerNodeKind::Generator;
    Vec3i pos{};
    float capacity_j = 0.0f;
    float max_charge_w = 0.0f;
    float max_discharge_w = 0.0f;
    float charge_j = 0.0f;
    std::uint8_t priority = 3;
    std::uint32_t network = kInvalidPowerNetwork;
    // Суточный профиль (только для Generator); Constant по умолчанию.
    GeneratorProfile profile = GeneratorProfile::Constant;
    // Лимиты, пересчитанные на текущий шаг (зависят от dt и запаса).
    float charge_cap_w = 0.0f;
    float discharge_cap_w = 0.0f;
  };

  // Привязка профиля к генератору. Живёт вне Node, чтобы пережить rebuild().
  struct GeneratorProfileEntry {
    EntityId entity = kNoEntity;
    GeneratorProfile profile = GeneratorProfile::Constant;
  };

  Impl() noexcept = default;
  explicit Impl(entt::registry& registry) noexcept : registry(&registry) {}

  entt::registry* registry = nullptr;

  // --- узлы и топология ---------------------------------------------------
  void add_node(EntityId e);
  void remove_node(EntityId e);
  void add_cable(EntityId a, EntityId b);
  bool has_node(EntityId e) const;
  std::uint32_t node_network(EntityId e) const;

  void rebuild();                      // пересобрать сети (union-find)
  void update(float dt_seconds);       // пересчёт 4 Гц
  float available_at(Vec3i pos) const; // Вт, свободные для нового узла

  // --- суточный профиль генерации (M6-POWER-02, модульный API) ------------
  // Время суток в часах [0,24); нормализуется. Влияет только на Solar/Wind.
  void set_time_of_day(float hours) noexcept;
  float time_of_day() const noexcept {
    return time_of_day_hours_;
  }
  // Профиль генератора по умолчанию Constant; переживает rebuild().
  void set_generator_profile(EntityId e, GeneratorProfile profile);
  GeneratorProfile generator_profile(EntityId e) const noexcept;

  // --- потребители (модульный API, не часть контракта) --------------------
  std::uint32_t add_consumer(EntityId e, Vec3i pos, float demand_w, std::uint8_t priority);
  void remove_consumer(EntityId e);
  bool set_consumer_demand(EntityId e, float demand_w);
  const PowerConsumerInfo* consumer(EntityId e) const;

  // --- доступ к состоянию --------------------------------------------------
  std::size_t node_count() const noexcept {
    return nodes.size();
  }
  std::size_t consumer_count() const noexcept {
    return consumers.size();
  }
  std::uint32_t network_count() const noexcept {
    return static_cast<std::uint32_t>(networks.size());
  }
  const std::vector<PowerNetworkStat>& network_stats() const noexcept {
    return networks;
  }
  const std::vector<PowerConsumerInfo>& consumer_info() const noexcept {
    return consumers;
  }

  // Полный пересчёт нужен, если топология менялась вне add/remove_node.
  bool topology_dirty() const noexcept {
    return topology_dirty_;
  }

  std::vector<EntityId> node_order;
  std::vector<Node> nodes;
  std::vector<std::uint32_t> parent;
  std::vector<std::pair<EntityId, EntityId>> cables;
  std::vector<GeneratorProfileEntry> generator_profiles;
  std::vector<PowerConsumerInfo> consumers;
  std::vector<std::uint32_t> priority_order;
  std::vector<PowerNetworkStat> networks;

  // Полдень по умолчанию: солнечный генератор без явной настройки времени
  // работает на полную мощность (Constant-генераторы от этого не зависят).
  float time_of_day_hours_ = 12.0f;

  bool topology_dirty_ = true;
  bool consumers_dirty_ = true;

private:
  int node_index(EntityId e) const;
  void rebuild_priority_order();
};

} // namespace nd
