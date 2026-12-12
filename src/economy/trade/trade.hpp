#pragma once

// ---------------------------------------------------------------------------
// src/economy/trade/trade.hpp — караваны и контракты (задача M8-TRADE-01).
//
// Зона: src/economy/trade/** (AGENTS.md §2). Контракт: contracts/economy.hpp.
//
// Модель (docs/SPEC.md §14):
//   * караваны трёх видов — вьючные (Pack), грузовые (Freight) и бронированные
//     (Armored). Вид определяет трюм, базовую охрану, скорость и риск;
//   * маршрут — между двумя торговыми постами; ETA считается из distance и
//     вида каравана (`travel_factor`), хранится как абсолютный тик прибытия;
//   * ежедневный шаг (`advance_day`) двигает время: караван либо прибывает на
//     пост (груз доставлен), либо, пока он в пути, может быть ограблен. Охрана
//     снижает шанс, полный комплект охраны (`guard_required`) — обнуляет;
//   * контракты: доставка/закупка/охрана (ContractKind из contracts/data.hpp),
//     с дедлайном, наградой (ItemStack) и репутацией. Прогресс двигается
//     явно (`advance_progress`) или сам при прибытии привязанного каравана;
//     награда и репутация выдаются по `claim`, провал по дедлайну/ограблению
//     штрафует репутацию;
//   * репутация фракции — [-1, 1], отдельно по фракциям, хранится в системе.
//
// Связь с рынком (цены) — ТОЛЬКО через `PriceSource` (колбэк). TradeSystem не
// включает market.hpp и не знает про MarketSystem: вызывающий связывает
// функцию оценки с рынком/реестром. Так trade остаётся отдельной зоной без
// прямой зависимости от src/economy/market/**.
//
// Без глобального состояния: всё принадлежит экземпляру TradeSystem. Идлы
// стабильны (1-based индекс, векторы только растут), поэтому ссылки из UI/сейва
// не инвалидируются. RAII: ручного выделения памяти нет, утечек быть не может.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/economy.hpp"

namespace nd {
namespace trade {

// Один игровой день = 1200 базовых тиков (docs/SPEC.md §3, contracts/core.hpp).
inline constexpr std::uint32_t kTradeTicksPerDay = kBaseTickHz * 60u;
static_assert(kTradeTicksPerDay == 1200u, "game day is 1200 base ticks");

// Вид каравана. Значения входят в формат данных; добавлять перед Count.
enum class CaravanKind : std::uint8_t {
  Pack = 0,    // вьючные: малый трюм, дёшево, без охраны по умолчанию
  Freight = 1, // грузовые: большой трюм, медленные
  Armored = 2, // бронированные: средний трюм, полный комплект охраны
  Count = 3,
};

// Неизменяемые параметры вида (compile-time, не глобальное состояние).
struct CaravanProfile {
  std::uint16_t capacity = 0;       // максимум единиц груза
  std::uint16_t base_guard = 0;     // охрана по умолчанию при спавне
  std::uint16_t guard_required = 0; // охрана, полностью снимающая риск (0 = нет)
  float travel_factor = 1.0f;       // >1 — медленнее (тиков на единицу пути)
  float risk_factor = 1.0f;         // множитель базового риска ограбления
};

// Профиль вида каравана. Возвращает значение (immutable), не ссылку.
CaravanProfile caravan_profile(CaravanKind kind) noexcept;

enum class CaravanStatus : std::uint8_t {
  EnRoute = 0, // в пути
  Arrived = 1, // дошёл до поста, груз выгружен
  Robbed = 2,  // ограблен в пути, груз потерян
};

// Маршрут между двумя торговыми постами. `distance` — абстрактные единицы
// (клетки карты); из них считается ETA с учётом вида каравана.
struct TradeRoute {
  std::uint16_t origin_post = 0;
  std::uint16_t destination_post = 0;
  std::uint32_t distance = 1;
};

// Рантайм-состояние каравана. Отдельно от контрактного `nd::Caravan`: здесь
// есть вид, маршрут, охрана, статус и связь с контрактом.
struct TradeCaravan {
  std::uint32_t id = 0;
  FactionId faction = 0;
  CaravanKind kind = CaravanKind::Pack;
  TradeRoute route;
  Vec3i world_pos{}; // gлобальная клетка карты
  std::vector<ItemStack> cargo;
  Tick depart_tick = 0;
  Tick eta_tick = 0; // абсолютный тик прибытия
  std::uint32_t guard = 0;
  CaravanStatus status = CaravanStatus::EnRoute;
  bool cargo_delivered = false;
  float delivered_value = 0.0f;     // стоимость доставленного груза (если есть PriceSource)
  std::uint32_t linked_contract = 0; // 0 = нет

  // Сумма единиц груза (ItemStack::count).
  std::uint32_t cargo_units() const noexcept;
};

// Событие караванной/контрактной жизни (для UI/летописи/тестов).
enum class TradeEventKind : std::uint8_t {
  Departed = 0,
  Arrived = 1,
  Robbed = 2,
  ContractCompleted = 3,
  ContractFailed = 4,
};

struct TradeEvent {
  TradeEventKind kind = TradeEventKind::Departed;
  std::uint32_t caravan = 0;
  std::uint32_t contract = 0;
  FactionId faction = 0;
  Tick tick = 0;
};

// Контракт. Использует контрактный `ContractKind` и `ItemStack::reward`.
struct TradeContract {
  std::uint32_t id = 0;
  ContractKind kind = ContractKind::Delivery;
  FactionId faction = 0;
  ItemStack reward{};
  Tick deadline = 0; // 0 = без срока
  std::uint32_t required = 0;
  std::uint32_t progress = 0;
  float reward_reputation = 0.10f;  // при успехе
  float penalty_reputation = 0.20f; // при провале
  bool completed = false;
  bool failed = false;
  bool claimed = false;          // награда уже выдана
  std::uint32_t linked_caravan = 0;
};

// Внешний источник цен. TradeSystem не включает market.hpp; вызывающий
// связывает колбэк с рынком/реестром. `unit_value` возвращает цену за единицу.
struct PriceSource {
  void* ctx = nullptr;
  float (*unit_value)(void* ctx, DefId good) = nullptr;

  // Стоимость стека: unit_value(def) * count; 0 если источника/цены нет.
  float value_of(const ItemStack& stack) const noexcept;
};

class TradeSystem {
public:
  struct Config {
    float robbery_base = 0.20f; // базовый дневной шанс ограбления в пути
    float max_robbery = 0.95f;  // потолок шанса
  };

  TradeSystem() = default;
  explicit TradeSystem(Config config) : config_(config) {}

  // Детерминированный сид для бросков ограбления.
  void set_seed(std::uint64_t seed) noexcept;

  // --- Караваны -----------------------------------------------------------
  // Спавнит караван; ETA = now + travel_ticks(route, kind). Возвращает id.
  std::uint32_t spawn_caravan(CaravanKind kind, FactionId faction, const TradeRoute& route,
                              Tick now);

  // Добавляет стек в трюм, если он в пути и влезает в capacity. Иначе false.
  bool add_cargo(std::uint32_t id, const ItemStack& stack);

  // Меняет охрану каравана в пути. false — караван не найден/уже не в пути.
  bool set_guard(std::uint32_t id, std::uint32_t guard) noexcept;

  // Связывает караван и контракт (обе стороны). false — нет id/караван не в пути.
  bool link_contract(std::uint32_t caravan_id, std::uint32_t contract_id) noexcept;

  const TradeCaravan* caravan(std::uint32_t id) const noexcept;

  // Остаток ETA (тиков) на момент now; 0 если прибыл/ограблен/нет id.
  Tick eta_ticks_remaining(std::uint32_t id, Tick now) const noexcept;

  // Текущий дневной шанс ограбления [0, max_robbery]; 0 вне пути или при
  // полном комплекте охраны. Чистая функция состояния каравана.
  float robbery_chance(const TradeCaravan& caravan) const noexcept;

  std::size_t caravan_count() const noexcept {
    return caravans_.size();
  }
  std::size_t arrived_count() const noexcept;
  std::size_t robbed_count() const noexcept;

  // --- Контракты ----------------------------------------------------------
  std::uint32_t add_contract(const TradeContract& contract);
  const TradeContract* contract(std::uint32_t id) const noexcept;

  // Продвигает прогресс (клэмп в required). true — контракт стал выполнен.
  bool advance_progress(std::uint32_t id, std::uint32_t units);

  // Выдаёт награду выполненного контракта: true — выдано сейчас.
  // `out_reward` (если не null) получает ItemStack награды; начисление
  // предмета в мир — за вызывающей стороной.
  bool claim(std::uint32_t id, ItemStack* out_reward = nullptr);

  std::size_t contract_count() const noexcept {
    return contracts_.size();
  }

  // --- Репутация ----------------------------------------------------------
  float reputation(FactionId faction) const noexcept;
  void set_reputation(FactionId faction, float value);

  // --- Ежедневный шаг -----------------------------------------------------
  // Двигает время до `now`: прибытия, ограбления, провалы по дедлайну.
  // `prices` (необязателен) оценивает доставленный груз.
  void advance_day(Tick now, const PriceSource* prices = nullptr);

  // --- События ------------------------------------------------------------
  const std::vector<TradeEvent>& events() const noexcept {
    return events_;
  }
  void clear_events() noexcept {
    events_.clear();
  }

private:
  TradeCaravan* caravan_mut(std::uint32_t id) noexcept;
  TradeContract* contract_mut(std::uint32_t id) noexcept;

  float& reputation_slot(FactionId faction);
  void apply_reputation(FactionId faction, float delta);

  void arrive(TradeCaravan& caravan, const PriceSource* prices, Tick now);
  void rob(TradeCaravan& caravan, Tick now);
  void fail_contract(TradeContract& contract, Tick now);

  Config config_{};
  Rng rng_{0x9E3779B97F4A7C15ull}; // детерминированный сид по умолчанию
  std::vector<TradeCaravan> caravans_;
  std::vector<TradeContract> contracts_;
  std::vector<float> reputation_;
  std::vector<TradeEvent> events_;
};

} // namespace trade
} // namespace nd
