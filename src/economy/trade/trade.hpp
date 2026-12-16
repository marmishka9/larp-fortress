#pragma once

// ---------------------------------------------------------------------------
// src/economy/trade/trade.hpp — караваны и контракты.
// Задача M8-TRADE-02 (расширение M8-TRADE-01).
//
// Зона: src/economy/trade/** (AGENTS.md §2). Контракт: contracts/economy.hpp.
//
// Модель (docs/SPEC.md §14):
//   * караваны трёх видов — вьючные (Pack), грузовые (Freight) и бронированные
//     (Armored). Вид определяет трюм, базовую охрану, скорость и риск;
//   * маршрут — между двумя торговыми постами; у маршрута есть длина в клетках
//     карты, необязательный явный срок в днях и координаты начала/конца дороги.
//     ETA считается из числа дней и вида каравана (`travel_factor`) и хранится
//     как абсолютный тик прибытия; `world_pos` линейно едет по дороге;
//   * жизненный цикл прибывшего каравана детерминирован от времени:
//     EnRoute -> Arriving -> Trading -> Leaving -> Gone. Длительности фаз
//     задаются Config; по умолчанию одна игровая фаза = один день. Переходы
//     пишут события для летописи/UI;
//   * опоздание: если караван впервые наблюдён после ETA, `late_days` растёт,
//     а стоимость доставленного груза умножается на price_factor
//     (1 - late_days * late_price_penalty, не ниже минимума). Оценка груза —
//     через PriceSource-колбэк; опоздание один раз бьёт по репутации фракции
//     только у каравана игрока — привязанного контрактом той же фракции
//     (M46-ECON-01, Config::late_reputation_penalty); пустой/NPC-караван или
//     чужой контракт репутацию не меняет. В суточном темпе без задержки
//     late_days == 0; опоздание достижимо через `delay_caravan` (буря/снег,
//     M47-ECON-LATE/D-014): задержка копится в `stall_days` (кап
//     Config::max_delay_days = 3), прибытие не раньше eta_tick +
//     stall_days * день, и на суточном шаге late_days == stall_days. Если
//     контракт уже провален/просрочен к моменту прибытия, штраф за опоздание
//     не применяется — двойного штрафа «дедлайн + опоздание» нет;
//   * риск ограбления растёт с загрузкой трюма (M46-ECON-01): ценный груз
//     притягивает бандитов, пустой караван рискует не больше прежнего.
//     Шанс = robbery_base * risk_factor * (1 - guard/guard_required) *
//     (1 + cargo_risk_weight * fill), с потолком max_robbery;
//   * контракты: доставка/закупка/охрана (ContractKind из contracts/data.hpp),
//     с дедлайном, наградой (ItemStack) и репутацией. Для доставки можно задать
//     `demand` (конкретный товар); товар списывается из трюма ровно один раз и
//     только если его достаточно. Delivery нельзя завершить без списания
//     (advance_progress требует goods_deducted). Прогресс охраны двигается
//     прибытием, остальные виды — явным `advance_progress` или прибытием
//     привязанного каравана; награда и репутация выдаются по `claim`, провал по
//     дедлайну/ограблению штрафует репутацию. Ограбление проваливает
//     привязанные Delivery и Escort;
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

// Потолок вклада загрузки в риск ограбления (M46-ECON-01). Множитель риска
// не превышает 2.0 даже при полностью забитом трюме: fill=1 и weight=1.0
// дают 1 + 1.0 * 1 = 2.0. Дефолт cargo_risk_weight = 0.5 (половина потолка):
// полный трюм поднимает риск на +50% (множитель 1.5), полупустой — на +25%
// (1.25), пустой — 0%. При базовом шансе 0.20/день это 0.20 → 0.30/день
// (Pack risk_factor 1.2: 0.24 → 0.36), то есть риск заметен, но не превращает
// каждый рейс в потерю; потолок 2× доступен только явным weight = 1.0.
inline constexpr float kMaxCargoRiskWeight = 1.0f;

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
  float travel_factor = 1.0f;       // >1 — медленнее (дней на единицу пути)
  float risk_factor = 1.0f;         // множитель базового риска ограбления
};

// Профиль вида каравана. Возвращает значение (immutable), не ссылку.
CaravanProfile caravan_profile(CaravanKind kind) noexcept;

enum class CaravanStatus : std::uint8_t {
  EnRoute = 0,        // в пути
  Arriving = 1,       // дошёл до поста, груз выгружен и оценён
  Arrived = Arriving, // legacy alias M8-TRADE-01: тот же момент прибытия
  Robbed = 2,         // ограблен в пути, груз потерян
  Trading = 3,        // торгует на посту
  Leaving = 4,        // сворачивает торговлю и уходит
  Gone = 5,           // покинул пост, жизненный цикл завершён
};

// Маршрут между двумя торговыми постами. `distance` — длина дороги в клетках
// глобальной карты; `days` — явный срок в днях (0 — вывести из distance и вида
// каравана). `origin`/`destination` — концы дороги для линейного движения
// world_pos; если не заданы, караван остаётся в (0,0,0).
struct TradeRoute {
  std::uint16_t origin_post = 0;
  std::uint16_t destination_post = 0;
  std::uint32_t distance = 1;
  std::uint32_t days = 0; // 0 = вывести из distance и CaravanKind
  Vec3i origin{};
  Vec3i destination{};
};

// Сколько дней займёт маршрут для данного вида каравана. Явный `route.days`
// имеет приоритет; иначе distance * travel_factor, минимум один день.
std::uint32_t route_days(const TradeRoute& route, CaravanKind kind) noexcept;

// ---------------------------------------------------------------------------
// Граф торговых постов (M8-TRADE-03)
//
// Посты — узлы, дороги — рёбра с длиной в клетках карты. Длины беззнаковые,
// поэтому отрицательных весов в графе нет по построению; `add_edge` отвергает
// нулевую и совпадающие концы. Кратчайший маршрут — детерминированный
// Дейкстра: при равной длине побеждает меньший PostId (стабильный tie-break),
// поэтому результат не зависит от порядка вставки рёбер/постов в памяти.
//
// Без глобального состояния: всё принадлежит экземпляру TradeGraph. Память —
// vector<vector<Arc>>, без map/unordered_map в горячем пути.
// ---------------------------------------------------------------------------

// 1-based id поста в графе. 0 — «нет поста».
using PostId = std::uint16_t;

// Сентинел недостижимой дистанции в shortest_distances().
inline constexpr std::uint32_t kUnreachableDistance = 0xFFFFFFFFu;

struct TradePost {
  PostId id = 0; // 1-based, совпадает с индексом+1 внутри графа
  Vec3i pos{};
  FactionId faction = 0;
};

// Дорога между двумя постами. Длина в клетках глобальной карты, >= 1.
struct TradeEdge {
  PostId from = 0;
  PostId to = 0;
  std::uint32_t distance = 1;
};

// Кратчайший путь между двумя постами. `posts` — source..destination
// включительно; пусто, если пути нет. `distance` — суммарная длина дорог.
struct TradePath {
  std::vector<PostId> posts;
  std::uint32_t distance = 0;

  bool reachable() const noexcept {
    return !posts.empty();
  }
};

class TradeGraph {
public:
  TradeGraph() = default;

  // Добавляет пост, возвращает его 1-based id. Позиция — клетка карты.
  PostId add_post(const Vec3i& pos, FactionId faction = 0);

  // Добавляет дорогу. false — нет таких постов, from == to или distance == 0.
  // bidirectional дублирует обратное ребро (по умолчанию дорога двусторонняя).
  bool add_edge(PostId from, PostId to, std::uint32_t distance, bool bidirectional = true);

  bool has_post(PostId id) const noexcept;
  const TradePost* post(PostId id) const noexcept;

  std::size_t post_count() const noexcept {
    return posts_.size();
  }
  // Число направленных рёбер (двусторонняя дорога даёт два).
  std::size_t edge_count() const noexcept {
    return edge_count_;
  }

  // Детерминированный Дейкстра. Недостижимость — путь с пустым posts.
  TradePath shortest_path(PostId from, PostId to) const;

  // Дистанции от `from` до всех постов; индекс — PostId (0 не используется,
  // размер = post_count()+1). Недостижимые — kUnreachableDistance.
  std::vector<std::uint32_t> shortest_distances(PostId from) const;

  // Строит TradeRoute по кратчайшему пути (distance и координаты концов).
  // `days` пробрасывается как явный срок (0 — вывести из distance и вида).
  // false — пути нет.
  bool route(PostId from, PostId to, TradeRoute& out, std::uint32_t days = 0) const;

private:
  struct Arc {
    PostId to = 0;
    std::uint32_t distance = 0;
  };

  std::vector<TradePost> posts_;       // индекс = id - 1
  std::vector<std::vector<Arc>> arcs_; // индекс = id - 1
  std::size_t edge_count_ = 0;         // направленные рёбра
};

// Рантайм-состояние каравана. Отдельно от контрактного `nd::Caravan`: здесь
// есть вид, маршрут, охрана, статус, фазы жизненного цикла и связь с
// контрактом.
struct TradeCaravan {
  std::uint32_t id = 0;
  FactionId faction = 0;
  CaravanKind kind = CaravanKind::Pack;
  TradeRoute route;
  Vec3i world_pos{}; // глобальная клетка карты, едет по дороге route
  std::vector<ItemStack> cargo;
  Tick depart_tick = 0;
  Tick eta_tick = 0;     // абсолютный тик прибытия
  Tick arrival_tick = 0; // тик, когда прибытие впервые наблюдено
  std::uint32_t planned_days = 0;
  std::uint32_t late_days = 0;   // на сколько дней опоздал (0 = вовремя)
  std::uint32_t stall_days = 0;  // дни задержки в пути (буря/снег, M47)
  float price_factor = 1.0f;     // множитель стоимости из-за опоздания
  Tick schedule_delay_ticks = 0; // сдвиг ETA из-за занятого слота прибытия
  std::uint32_t guard = 0;
  CaravanStatus status = CaravanStatus::EnRoute;
  bool cargo_delivered = false;
  float delivered_value = 0.0f;      // стоимость доставленного груза (если есть PriceSource)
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
  Trading = 5,
  Leaving = 6,
  Gone = 7,
  Delayed = 8,
  Rerouted = 9, // маршрут изменён, ETA переназначена (M8-TRADE-03)
};

struct TradeEvent {
  TradeEventKind kind = TradeEventKind::Departed;
  std::uint32_t caravan = 0;
  std::uint32_t contract = 0;
  FactionId faction = 0;
  Tick tick = 0;
  float value = 0.0f;          // стоимость груза / награды, если применимо
  std::uint32_t late_days = 0; // опоздание на момент события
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
  bool claimed = false; // награда уже выдана
  std::uint32_t linked_caravan = 0;
  ItemStack demand{};          // требуемый товар; def == 0 — любой товар
  bool goods_deducted = false; // товар по контракту уже списан
  // M47-ECON-TRADE-01/D-014: флаги оффера. По умолчанию контракт считается
  // принятым (accepted = true) — так все существующие контракты M8 работают
  // без изменений; открытый оффер создаётся с accepted = false.
  bool accepted = true;    // оффер принят (иначе — открытое предложение)
  bool declined = false;   // оффер отклонён или истёк без принятия (без штрафа)
  bool negotiated = false; // «торг» по офферу уже применён (ровно один раз)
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
    // Длительности фаз прибывшего каравана в тиках. По умолчанию день на фазу.
    std::uint32_t arriving_ticks = kTradeTicksPerDay;
    std::uint32_t trading_ticks = kTradeTicksPerDay;
    std::uint32_t leaving_ticks = kTradeTicksPerDay;
    // Доля стоимости, теряемая за каждый день опоздания, и нижняя граница
    // множителя цены.
    float late_price_penalty = 0.15f;
    float min_late_price_factor = 0.20f;
    // Минимальный шаг между прибытиями в один пост (M8-TRADE-03). Если слот
    // занят другим караваном, ETA сдвигается на целое число таких шагов; так
    // расписание не создаёт два каравана в одном посте одновременно.
    std::uint32_t arrival_slot_ticks = kTradeTicksPerDay;
    // M46-ECON-01: насколько загрузка трюма повышает риск ограбления. Множитель
    // риска = 1 + cargo_risk_weight * fill (fill в [0, 1]), то есть пустой
    // караван сохраняет прежний риск, полный — до (1 + weight). Значение
    // зажимается в [0, kMaxCargoRiskWeight].
    // 0.5 = половина потолка: полный трюм +50% риска (×1.5), полупустой +25%
    // (×1.25); потолок 2× kMaxCargoRiskWeight = 1.0 — край кноба, не дефолт.
    float cargo_risk_weight = 0.5f;
    // M46-ECON-01: опоздание бьёт по репутации у фракции прибытия только для
    // каравана игрока (linked_contract != 0, контракт той же фракции):
    // delta = min(late_days * late_reputation_penalty, max_late_reputation_penalty).
    // Применяется один раз, в момент первого наблюдения прибытия; пустой/NPC-
    // караван репутацию не меняет. Двойного штрафа с провалом по дедлайну нет:
    // если контракт уже failed/claimed/completed или дедлайн наступил в этот
    // же тик, штраф за опоздание пропускается (penalty_reputation уже спишет).
    // Числа: 0.05 = четверть дефолтного провала контракта (penalty 0.20), один
    // день бури/снега даёт −0.05; max 0.30 = 6 дней до капа = 1.5× провала,
    // то есть опоздание не обнуляет репутацию целиком. При сроке оффера 4 дня
    // и капе задержки 3 дня типичный штраф −0.05..−0.15.
    float late_reputation_penalty = 0.05f;
    float max_late_reputation_penalty = 0.30f;
    // M47-ECON-LATE/D-014: кап дней задержки в пути (буря/снег). 3 дня на
    // рейс при сроке контракта 4 дня оставляют один день запаса до провала;
    // max_delay_days == 0 отключает delay_caravan (опоздание недостижимо),
    // отрицательных значений тип не допускает.
    std::uint32_t max_delay_days = 3;
    // M47-ECON-TRADE-01/D-014: «торг» (negotiate_contract) — ровно один раз на
    // оффер. Награда: min(255, ceil(count * (1 + negotiate_reward_bonus)));
    // репутация фракции −negotiate_reputation_cost сразу; принятие после торга
    // сокращает срок на negotiate_deadline_penalty_days (минимум 0 дней).
    // Числа — docs/design/m47-trade-market.md §4: 0.25 бонуса, 0.02 репутации,
    // 1 день; вне диапазона (отрицательные/NaN) санитизируются в 0.
    float negotiate_reward_bonus = 0.25f;
    float negotiate_reputation_cost = 0.02f;
    std::uint32_t negotiate_deadline_penalty_days = 1;
  };

  TradeSystem() = default;
  explicit TradeSystem(Config config) : config_(config) {}

  // Детерминированный сид для бросков ограбления.
  void set_seed(std::uint64_t seed) noexcept;

  // --- Караваны -----------------------------------------------------------
  // Спавнит караван; ETA = now + planned_days * kTradeTicksPerDay. Возвращает id.
  std::uint32_t spawn_caravan(CaravanKind kind, FactionId faction, const TradeRoute& route,
                              Tick now);

  // Добавляет стек в трюм, если он в пути и влезает в capacity. Иначе false.
  bool add_cargo(std::uint32_t id, const ItemStack& stack);

  // Меняет охрану каравана в пути. false — караван не найден/уже не в пути.
  bool set_guard(std::uint32_t id, std::uint32_t guard) noexcept;

  // M47-ECON-LATE/D-014: задерживает EnRoute-караван игрока (linked_contract
  // != 0) на `days` дней (буря/снег). Прибытие происходит не раньше eta_tick +
  // stall_days * kTradeTicksPerDay; на суточном шаге late_days == stall_days,
  // и штраф за опоздание становится достижимым без пропуска суток. false —
  // нет id, караван не EnRoute, NPC (linked_contract == 0), days == 0 или
  // stall_days + days > max_delay_days; состояние при false не меняется.
  bool delay_caravan(std::uint32_t id, std::uint32_t days) noexcept;

  // Связывает караван и контракт (обе стороны). false — нет id/караван не в пути.
  bool link_contract(std::uint32_t caravan_id, std::uint32_t contract_id) noexcept;

  const TradeCaravan* caravan(std::uint32_t id) const noexcept;

  // Остаток ETA (тиков) на момент now с учётом stall_days (задержки в пути);
  // 0 если прибыл/ограблен/нет id.
  Tick eta_ticks_remaining(std::uint32_t id, Tick now) const noexcept;

  // --- Граф и расписание (M8-TRADE-03) ------------------------------------
  // Планирует караван по кратчайшему маршруту между постами графа. Возвращает
  // id каравана или 0, если пути нет. ETA берётся из длины маршрута и сдвигается
  // на целое число `Config::arrival_slot_ticks`, пока слот прибытия в посту
  // занят другим караваном (конфликт прибытия). Сдвиг пишется в
  // `TradeCaravan::schedule_delay_ticks`.
  std::uint32_t schedule_caravan(CaravanKind kind, FactionId faction, const TradeGraph& graph,
                                 PostId from, PostId to, Tick now);

  // Переназначает маршрут каравана в пути и пересчитывает ETA от `now`; слот
  // прибытия в новом посту снова проверяется на конфликт. false — нет id или
  // караван уже не в пути.
  bool reroute_caravan(std::uint32_t id, const TradeRoute& route, Tick now);

  // Следующий свободный тик прибытия в посту (0 — брони нет). Нужен UI/тестам;
  // растёт монотонно по мере планирования.
  Tick next_free_arrival(PostId post) const noexcept;

  // Текущий дневной шанс ограбления [0, max_robbery]; 0 вне пути или при
  // полном комплекте охраны. Чистая функция состояния каравана.
  float robbery_chance(const TradeCaravan& caravan) const noexcept;

  // M47-ECON-TRADE-01: тот же дневной шанс ограбления без экземпляра каравана
  // (UI/офферы/тесты): kind + guard + cargo_units. Совпадает с
  // robbery_chance(caravan) при status == EnRoute. guard >= guard_required -> 0;
  // cargo_units == 0 даёт базовый шанс, cargo_units == capacity умножает на
  // (1 + cargo_risk_weight). NaN/отрицательные cargo_units санитизируются в 0
  // (clamp_unit), загрузка выше capacity зажимается в 1.
  float robbery_chance_for(CaravanKind kind, std::uint32_t guard, float cargo_units) const noexcept;

  std::size_t caravan_count() const noexcept {
    return caravans_.size();
  }
  std::size_t arrived_count() const noexcept;
  std::size_t robbed_count() const noexcept;

  // --- Контракты ----------------------------------------------------------
  std::uint32_t add_contract(const TradeContract& contract);
  const TradeContract* contract(std::uint32_t id) const noexcept;

  // --- Офферы контрактов (M47-ECON-TRADE-01/D-014) ------------------------
  // Принимает открытый оффер (accepted == false): accepted = true, deadline =
  // now + deadline_days * kTradeTicksPerDay. false — нет id, контракт уже
  // accepted/declined/completed/claimed/failed или оффер истёк (deadline != 0
  // && now >= deadline); состояние при false не меняется. deadline_days
  // санитизируется: negotiated вычитает negotiate_deadline_penalty_days (пол 0),
  // сумма тиков насыщается на максимуме Tick без переполнения.
  bool accept_contract(std::uint32_t id, Tick now, std::uint32_t deadline_days);

  // Отклоняет открытый оффер (accepted == false): declined = true, без
  // изменения репутации и без события ContractFailed. false — нет id или
  // оффер уже declined/accepted/completed/claimed/failed; принятые и
  // завершённые контракты не отменяются.
  bool decline_contract(std::uint32_t id) noexcept;

  // «Торг» по открытому офферу ровно один раз: reward.count = min(255,
  // ceil(count * (1 + negotiate_reward_bonus))), репутация фракции
  // −negotiate_reputation_cost, negotiated = true. Повторный/принятый/
  // отклонённый/завершённый/полученный/проваленный -> false без изменения
  // награды и репутации.
  bool negotiate_contract(std::uint32_t id);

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
  // Двигает время до `now`: движение по дороге, прибытия (с опозданием и
  // оценкой груза), ограбления, фазы Arriving -> Trading -> Leaving -> Gone и
  // провалы по дедлайну. `prices` (необязателен) оценивает доставленный груз.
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

  void update_world_pos(TradeCaravan& caravan, Tick now) noexcept;
  void begin_arrival(TradeCaravan& caravan, const PriceSource* prices, Tick now);
  void advance_phases(TradeCaravan& caravan, Tick now);
  void fulfill_contract(TradeCaravan& caravan);
  void rob(TradeCaravan& caravan, Tick now);
  void fail_contract(TradeContract& contract, Tick now);

  // Бронирует ближайший свободный тик прибытия в посту >= desired. Возвращает
  // назначенный тик; обновляет монотонную бронь поста.
  Tick reserve_arrival(PostId post, Tick desired);

  Config config_{};
  Rng rng_{0x9E3779B97F4A7C15ull}; // детерминированный сид по умолчанию
  std::vector<TradeCaravan> caravans_;
  std::vector<TradeContract> contracts_;
  std::vector<float> reputation_;
  std::vector<TradeEvent> events_;
  // Брони прибытий по постам: индекс — PostId (0 не используется), значение —
  // следующий свободный тик. Растёт монотонно (M8-TRADE-03).
  std::vector<Tick> post_reserved_;
};

} // namespace trade
} // namespace nd
