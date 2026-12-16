// src/economy/trade/trade.cpp — караваны и контракты.
// Задача M8-TRADE-02 (расширение M8-TRADE-01).
//
// Зона: src/economy/trade/** (AGENTS.md §2). Контракт: contracts/economy.hpp.
//
// Устройство:
//   * caravans_/contracts_ только растут, id = 1-based индекс, поэтому ссылки
//     стабильны и переживают ежедневные шаги;
//   * advance_day за один проход: движение по дороге, прибытия, броски
//     ограбления для тех, кто ещё в пути, фазы прибывших и провалы контрактов
//     по дедлайну. Аллокаций в цикле нет, если не произошло событие (вектор
//     событий растёт только на событиях);
//   * жизненный цикл: EnRoute -> Arriving -> Trading -> Leaving -> Gone.
//     Фазы отсчитываются от `arrival_tick` (момент, когда прибытие впервые
//     наблюдено) и длительностей Config. Поэтому цикл детерминирован от
//     времени вызовов advance_day;
//   * движение по дороге: world_pos линейно интерполируется между route.origin
//     и route.destination по прошедшей доле ETA; при прибытии ставится в
//     destination;
//   * опоздание: late_days = (arrival_tick - eta_tick) / день; price_factor =
//     clamp(1 - late_days * late_price_penalty, min_late_price_factor, 1).
//     delivered_value = gross * price_factor. Опоздание один раз вычитает из
//     репутации фракции min(late_days * late_reputation_penalty,
//     max_late_reputation_penalty) только у каравана игрока (linked_contract
//     той же фракции, контракт указывает обратно на этот караван); NPC/чужой
//     контракт репутацию не меняют (M46-ECON-01). Задержка в пути
//     (delay_caravan, M47) копится в stall_days, прибытие не раньше eta_tick +
//     stall_days * день, поэтому на суточном шаге late_days == stall_days —
//     штраф достижим без пропуска суток. Если контракт уже failed/claimed/
//     completed или его дедлайн наступил к прибытию, штраф за опоздание
//     пропускается (fail_contract уже списал penalty_reputation; двойного
//     штрафа нет);
//   * ограбление: chance = robbery_base * risk_factor * (1 - guard/guard_required)
//     * (1 + cargo_risk_weight * fill), при guard >= guard_required — 0.
//     Загрузка трюма повышает риск, пустой трюм — нет (M46-ECON-01).
//     Ограбление теряет груз и проваливает привязанные контракты доставки и
//     охраны (Delivery/Escort);
//   * контракт доставки выполняется только если в трюме достаточно товара
//     (demand.def == 0 — любой товар, иначе совпадение def/material). Товар
//     списывается один раз, после чего goods_deducted = true; прямой
//     advance_progress для Delivery без этого флага отклоняется. Охрана
//     продвигается на 1 за прибытие;
//   * репутация фракций — [-1, 1]; успех добавляет reward_reputation, провал
//     вычитает penalty_reputation.
//
// Владение: всё состояние в полях TradeSystem; ручного выделения памяти нет.

#include "trade.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <queue>
#include <utility>

#include "contracts/core.hpp"

namespace nd {
namespace trade {
namespace {

constexpr std::uint32_t kMaxTravelTicks = 4294967040u; // ниже UINT32_MAX, без переполнения

// Тики пути: planned_days * kTradeTicksPerDay, с потолком под uint32.
std::uint32_t travel_ticks(const TradeRoute& route, CaravanKind kind) noexcept {
  const std::uint64_t ticks =
      static_cast<std::uint64_t>(route_days(route, kind)) * kTradeTicksPerDay;
  if (ticks >= kMaxTravelTicks) {
    return kMaxTravelTicks;
  }
  return static_cast<std::uint32_t>(ticks);
}

float clamp_reputation(float value) noexcept {
  if (value > 1.0f) {
    return 1.0f;
  }
  if (value < -1.0f) {
    return -1.0f;
  }
  return value;
}

// NaN-safe зажим в [0, 1]: отрицательные и NaN превращаются в 0.
float clamp_unit(float value) noexcept {
  if (!(value > 0.0f)) {
    return 0.0f;
  }
  if (value > 1.0f) {
    return 1.0f;
  }
  return value;
}

// Совпадает ли стек с требуемым товаром контракта. def == 0 — любой товар;
// material == 0 — материал не важен.
bool stack_matches(const ItemStack& stack, const ItemStack& demand) noexcept {
  if (demand.def != 0 && stack.def != demand.def) {
    return false;
  }
  if (demand.material != 0 && stack.material != demand.material) {
    return false;
  }
  return true;
}

std::uint32_t matching_units(const std::vector<ItemStack>& cargo,
                             const ItemStack& demand) noexcept {
  std::uint32_t total = 0;
  for (const ItemStack& stack : cargo) {
    if (stack_matches(stack, demand)) {
      total += stack.count;
    }
  }
  return total;
}

// Списывает до `units` подходящих единиц. Возвращает фактически списанное.
//
// Инвариант: ItemStack::count — uint8 (1..255). Перенос за один стек не может
// превышать 255, поэтому `take` явно ограничивается min(remaining, 255, count);
// вычитание идёт в uint32 и не переполняет uint8.
std::uint32_t deduct_cargo(std::vector<ItemStack>& cargo, const ItemStack& demand,
                           std::uint32_t units) {
  constexpr std::uint32_t kMaxStackCount = 255; // ItemStack::count is uint8
  std::uint32_t remaining = units;
  for (auto it = cargo.begin(); it != cargo.end() && remaining > 0;) {
    if (!stack_matches(*it, demand)) {
      ++it;
      continue;
    }
    const std::uint32_t take =
        std::min(remaining, std::min<std::uint32_t>(kMaxStackCount, it->count));
    it->count = static_cast<std::uint8_t>(it->count - take);
    remaining -= take;
    if (it->count == 0) {
      it = cargo.erase(it);
    } else {
      ++it;
    }
  }
  return units - remaining;
}

std::int16_t lerp_axis(std::int16_t from, std::int16_t to, float t) noexcept {
  const float value =
      static_cast<float>(from) + (static_cast<float>(to) - static_cast<float>(from)) * t;
  if (value <= -32768.0f) {
    return -32768;
  }
  if (value >= 32767.0f) {
    return 32767;
  }
  return static_cast<std::int16_t>(value);
}

} // namespace

CaravanProfile caravan_profile(CaravanKind kind) noexcept {
  switch (kind) {
  case CaravanKind::Pack:
    return CaravanProfile{40, 0, 2, 1.0f, 1.2f};
  case CaravanKind::Freight:
    return CaravanProfile{200, 1, 3, 2.0f, 1.0f};
  case CaravanKind::Armored:
    return CaravanProfile{80, 3, 3, 1.5f, 0.5f};
  case CaravanKind::Count:
    break;
  }
  return CaravanProfile{40, 0, 2, 1.0f, 1.0f};
}

std::uint32_t route_days(const TradeRoute& route, CaravanKind kind) noexcept {
  if (route.days > 0) {
    return route.days;
  }
  const CaravanProfile profile = caravan_profile(kind);
  const std::uint32_t distance = route.distance == 0 ? 1u : route.distance;
  float days = static_cast<float>(distance) * profile.travel_factor;
  if (days < 1.0f) {
    days = 1.0f;
  }
  constexpr float kMaxDays = 4294967040.0f;
  if (days >= kMaxDays) {
    return kMaxTravelTicks;
  }
  return static_cast<std::uint32_t>(days);
}

// ---------------------------------------------------------------------------
// TradeGraph (M8-TRADE-03)
// ---------------------------------------------------------------------------

PostId TradeGraph::add_post(const Vec3i& pos, FactionId faction) {
  if (posts_.size() >= static_cast<std::size_t>(0xFFFFu)) {
    return 0; // id space exhausted (PostId is uint16)
  }
  TradePost post;
  post.id = static_cast<PostId>(posts_.size() + 1);
  post.pos = pos;
  post.faction = faction;
  posts_.push_back(post);
  arcs_.emplace_back();
  return post.id;
}

bool TradeGraph::add_edge(PostId from, PostId to, std::uint32_t distance, bool bidirectional) {
  if (!has_post(from) || !has_post(to) || from == to || distance == 0) {
    return false;
  }
  arcs_[static_cast<std::size_t>(from - 1)].push_back(Arc{to, distance});
  ++edge_count_;
  if (bidirectional) {
    arcs_[static_cast<std::size_t>(to - 1)].push_back(Arc{from, distance});
    ++edge_count_;
  }
  return true;
}

bool TradeGraph::has_post(PostId id) const noexcept {
  return id != 0 && static_cast<std::size_t>(id) <= posts_.size();
}

const TradePost* TradeGraph::post(PostId id) const noexcept {
  if (!has_post(id)) {
    return nullptr;
  }
  return &posts_[static_cast<std::size_t>(id - 1)];
}

TradePath TradeGraph::shortest_path(PostId from, PostId to) const {
  TradePath path;
  if (!has_post(from) || !has_post(to)) {
    return path;
  }
  if (from == to) {
    path.posts.push_back(from);
    path.distance = 0;
    return path;
  }

  const std::size_t count = posts_.size();
  std::vector<std::uint32_t> dist(count, kUnreachableDistance);
  std::vector<PostId> prev(count, 0);

  using Entry = std::pair<std::uint32_t, PostId>;
  // std::greater on (distance, PostId) gives the smallest distance first and a
  // stable PostId tie-break, so the route is independent of memory order.
  std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;

  dist[static_cast<std::size_t>(from - 1)] = 0;
  queue.push(Entry{0, from});

  while (!queue.empty()) {
    const Entry current = queue.top();
    queue.pop();
    const PostId node = current.second;
    if (current.first != dist[static_cast<std::size_t>(node - 1)]) {
      continue; // stale entry
    }
    if (node == to) {
      break;
    }
    for (const Arc& arc : arcs_[static_cast<std::size_t>(node - 1)]) {
      const std::uint64_t sum =
          static_cast<std::uint64_t>(current.first) + static_cast<std::uint64_t>(arc.distance);
      const std::uint32_t candidate =
          sum >= kUnreachableDistance ? kUnreachableDistance - 1u : static_cast<std::uint32_t>(sum);
      const std::size_t index = static_cast<std::size_t>(arc.to - 1);
      if (candidate < dist[index]) {
        dist[index] = candidate;
        prev[index] = node;
        queue.push(Entry{candidate, arc.to});
      }
    }
  }

  const std::uint32_t total = dist[static_cast<std::size_t>(to - 1)];
  if (total == kUnreachableDistance) {
    return path; // unreachable -> empty posts
  }

  path.distance = total;
  for (PostId at = to; at != 0;) {
    path.posts.push_back(at);
    if (at == from) {
      break;
    }
    at = prev[static_cast<std::size_t>(at - 1)];
  }
  if (path.posts.back() != from) {
    path.posts.clear(); // defensive: should not happen with a valid parent chain
    path.distance = 0;
    return path;
  }
  std::reverse(path.posts.begin(), path.posts.end());
  return path;
}

std::vector<std::uint32_t> TradeGraph::shortest_distances(PostId from) const {
  std::vector<std::uint32_t> out(posts_.size() + 1, kUnreachableDistance);
  if (!has_post(from)) {
    return out;
  }
  out[static_cast<std::size_t>(from)] = 0;

  using Entry = std::pair<std::uint32_t, PostId>;
  std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
  queue.push(Entry{0, from});

  while (!queue.empty()) {
    const Entry current = queue.top();
    queue.pop();
    const PostId node = current.second;
    if (current.first != out[static_cast<std::size_t>(node)]) {
      continue;
    }
    for (const Arc& arc : arcs_[static_cast<std::size_t>(node - 1)]) {
      const std::uint64_t sum =
          static_cast<std::uint64_t>(current.first) + static_cast<std::uint64_t>(arc.distance);
      const std::uint32_t candidate =
          sum >= kUnreachableDistance ? kUnreachableDistance - 1u : static_cast<std::uint32_t>(sum);
      if (candidate < out[static_cast<std::size_t>(arc.to)]) {
        out[static_cast<std::size_t>(arc.to)] = candidate;
        queue.push(Entry{candidate, arc.to});
      }
    }
  }
  return out;
}

bool TradeGraph::route(PostId from, PostId to, TradeRoute& out, std::uint32_t days) const {
  const TradePath path = shortest_path(from, to);
  if (!path.reachable()) {
    return false;
  }
  out = TradeRoute{};
  out.origin_post = from;
  out.destination_post = to;
  out.distance = path.distance;
  out.days = days;
  if (const TradePost* a = post(from)) {
    out.origin = a->pos;
  }
  if (const TradePost* b = post(to)) {
    out.destination = b->pos;
  }
  return true;
}

float PriceSource::value_of(const ItemStack& stack) const noexcept {
  if (unit_value == nullptr) {
    return 0.0f;
  }
  const float unit = unit_value(ctx, stack.def);
  if (!(unit > 0.0f)) {
    return 0.0f;
  }
  return unit * static_cast<float>(stack.count);
}

std::uint32_t TradeCaravan::cargo_units() const noexcept {
  std::uint32_t total = 0;
  for (const ItemStack& stack : cargo) {
    total += stack.count;
  }
  return total;
}

void TradeSystem::set_seed(std::uint64_t seed) noexcept {
  // Рассеиваем 0/соседние сиды, чтобы поток не вырождался.
  rng_.state = seed ^ 0x9E3779B97F4A7C15ull;
}

TradeCaravan* TradeSystem::caravan_mut(std::uint32_t id) noexcept {
  if (id == 0 || static_cast<std::size_t>(id) > caravans_.size()) {
    return nullptr;
  }
  return &caravans_[static_cast<std::size_t>(id - 1)];
}

const TradeCaravan* TradeSystem::caravan(std::uint32_t id) const noexcept {
  if (id == 0 || static_cast<std::size_t>(id) > caravans_.size()) {
    return nullptr;
  }
  return &caravans_[static_cast<std::size_t>(id - 1)];
}

std::uint32_t TradeSystem::spawn_caravan(CaravanKind kind, FactionId faction,
                                         const TradeRoute& route, Tick now) {
  const CaravanProfile profile = caravan_profile(kind);

  TradeCaravan caravan;
  caravan.id = static_cast<std::uint32_t>(caravans_.size()) + 1;
  caravan.faction = faction;
  caravan.kind = kind;
  caravan.route = route;
  caravan.world_pos = route.origin;
  caravan.depart_tick = now;
  caravan.planned_days = route_days(route, kind);
  caravan.eta_tick = now + static_cast<Tick>(travel_ticks(route, kind));
  caravan.guard = profile.base_guard;
  caravans_.push_back(std::move(caravan));

  events_.push_back(TradeEvent{TradeEventKind::Departed, caravans_.back().id, 0, faction, now});
  return caravans_.back().id;
}

bool TradeSystem::add_cargo(std::uint32_t id, const ItemStack& stack) {
  TradeCaravan* caravan = caravan_mut(id);
  if (caravan == nullptr || caravan->status != CaravanStatus::EnRoute || stack.count == 0) {
    return false;
  }
  const CaravanProfile profile = caravan_profile(caravan->kind);
  const std::uint32_t used = caravan->cargo_units();
  const std::uint32_t incoming = stack.count;
  if (used + incoming > profile.capacity) {
    return false;
  }
  caravan->cargo.push_back(stack);
  return true;
}

bool TradeSystem::set_guard(std::uint32_t id, std::uint32_t guard) noexcept {
  TradeCaravan* caravan = caravan_mut(id);
  if (caravan == nullptr || caravan->status != CaravanStatus::EnRoute) {
    return false;
  }
  caravan->guard = guard;
  return true;
}

bool TradeSystem::delay_caravan(std::uint32_t id, std::uint32_t days) noexcept {
  TradeCaravan* caravan = caravan_mut(id);
  if (caravan == nullptr || caravan->status != CaravanStatus::EnRoute || days == 0 ||
      caravan->linked_contract == 0) {
    return false; // NPC-караван не задерживается (D-014)
  }
  const std::uint32_t cap = config_.max_delay_days;
  if (cap == 0 || caravan->stall_days >= cap || days > cap - caravan->stall_days) {
    return false; // 0 отключает задержку; сверх капа состояние не меняем
  }
  caravan->stall_days += days;
  return true;
}

bool TradeSystem::link_contract(std::uint32_t caravan_id, std::uint32_t contract_id) noexcept {
  TradeCaravan* caravan = caravan_mut(caravan_id);
  TradeContract* contract = contract_mut(contract_id);
  if (caravan == nullptr || contract == nullptr || caravan->status != CaravanStatus::EnRoute) {
    return false;
  }
  caravan->linked_contract = contract_id;
  contract->linked_caravan = caravan_id;
  return true;
}

Tick TradeSystem::eta_ticks_remaining(std::uint32_t id, Tick now) const noexcept {
  const TradeCaravan* caravan = this->caravan(id);
  if (caravan == nullptr || caravan->status != CaravanStatus::EnRoute) {
    return 0;
  }
  const Tick effective_eta =
      caravan->eta_tick + static_cast<Tick>(caravan->stall_days) * kTradeTicksPerDay;
  if (effective_eta <= now) {
    return 0;
  }
  return effective_eta - now;
}

Tick TradeSystem::reserve_arrival(PostId post, Tick desired) {
  if (post == 0) {
    return desired; // no post: nothing to book
  }
  const std::size_t index = static_cast<std::size_t>(post);
  if (post_reserved_.size() <= index) {
    post_reserved_.resize(index + 1, 0);
  }
  const Tick slot = config_.arrival_slot_ticks > 0 ? config_.arrival_slot_ticks : 1;
  Tick assigned = desired;
  Tick& reserved = post_reserved_[index];
  if (assigned < reserved) {
    // Round the wait up to a whole number of slots, so two caravans never get
    // the same arrival tick at one post.
    const Tick delta = reserved - assigned;
    const Tick steps = (delta + slot - 1) / slot;
    assigned += steps * slot;
  }
  reserved = assigned + slot;
  return assigned;
}

Tick TradeSystem::next_free_arrival(PostId post) const noexcept {
  const std::size_t index = static_cast<std::size_t>(post);
  if (post == 0 || index >= post_reserved_.size()) {
    return 0;
  }
  return post_reserved_[index];
}

std::uint32_t TradeSystem::schedule_caravan(CaravanKind kind, FactionId faction,
                                            const TradeGraph& graph, PostId from, PostId to,
                                            Tick now) {
  TradeRoute route;
  if (!graph.route(from, to, route)) {
    return 0; // unreachable: no caravan is spawned
  }
  const std::uint32_t id = spawn_caravan(kind, faction, route, now);
  TradeCaravan* caravan = caravan_mut(id);
  if (caravan == nullptr) {
    return id;
  }
  const Tick desired = caravan->eta_tick;
  const Tick assigned = reserve_arrival(route.destination_post, desired);
  caravan->eta_tick = assigned;
  caravan->schedule_delay_ticks = assigned - desired;
  return id;
}

bool TradeSystem::reroute_caravan(std::uint32_t id, const TradeRoute& route, Tick now) {
  TradeCaravan* caravan = caravan_mut(id);
  if (caravan == nullptr || caravan->status != CaravanStatus::EnRoute) {
    return false;
  }
  caravan->route = route;
  caravan->planned_days = route_days(route, caravan->kind);
  caravan->depart_tick = now;
  caravan->eta_tick = now + static_cast<Tick>(travel_ticks(route, caravan->kind));
  caravan->world_pos = route.origin;
  caravan->arrival_tick = 0;
  caravan->late_days = 0;
  caravan->stall_days = 0;
  caravan->price_factor = 1.0f;
  caravan->cargo_delivered = false;

  const Tick desired = caravan->eta_tick;
  const Tick assigned = reserve_arrival(route.destination_post, desired);
  caravan->eta_tick = assigned;
  caravan->schedule_delay_ticks = assigned - desired;

  events_.push_back(TradeEvent{TradeEventKind::Rerouted, caravan->id, caravan->linked_contract,
                               caravan->faction, now, 0.0f, 0u});
  return true;
}

float TradeSystem::robbery_chance_for(CaravanKind kind, std::uint32_t guard,
                                      float cargo_units) const noexcept {
  const CaravanProfile profile = caravan_profile(kind);
  if (profile.guard_required == 0 || guard >= profile.guard_required) {
    return 0.0f;
  }
  const float openness =
      1.0f - static_cast<float>(guard) / static_cast<float>(profile.guard_required);
  // Загрузка трюма (M46-ECON-01): полный трюм поднимает риск до (1 + weight),
  // пустой оставляет базовый шанс. Вес зажимается в [0, kMaxCargoRiskWeight].
  // clamp_unit также санитизирует NaN/отрицательные cargo_units в 0 и
  // зажимает загрузку выше capacity в 1.
  float cargo_factor = 1.0f;
  if (profile.capacity > 0) {
    const float fill = clamp_unit(cargo_units / static_cast<float>(profile.capacity));
    const float raw_weight = config_.cargo_risk_weight;
    const float weight =
        !(raw_weight > 0.0f)
            ? 0.0f
            : (raw_weight < kMaxCargoRiskWeight ? raw_weight : kMaxCargoRiskWeight);
    cargo_factor += weight * fill;
  }
  float chance = config_.robbery_base * profile.risk_factor * openness * cargo_factor;
  if (chance > config_.max_robbery) {
    chance = config_.max_robbery;
  }
  if (!(chance > 0.0f)) {
    chance = 0.0f; // отрицательные и NaN -> 0
  }
  return chance;
}

float TradeSystem::robbery_chance(const TradeCaravan& caravan) const noexcept {
  if (caravan.status != CaravanStatus::EnRoute) {
    return 0.0f;
  }
  return robbery_chance_for(caravan.kind, caravan.guard, static_cast<float>(caravan.cargo_units()));
}

std::size_t TradeSystem::arrived_count() const noexcept {
  std::size_t count = 0;
  for (const TradeCaravan& caravan : caravans_) {
    switch (caravan.status) {
    case CaravanStatus::Arriving:
    case CaravanStatus::Trading:
    case CaravanStatus::Leaving:
    case CaravanStatus::Gone:
      ++count;
      break;
    default:
      break;
    }
  }
  return count;
}

std::size_t TradeSystem::robbed_count() const noexcept {
  std::size_t count = 0;
  for (const TradeCaravan& caravan : caravans_) {
    if (caravan.status == CaravanStatus::Robbed) {
      ++count;
    }
  }
  return count;
}

TradeContract* TradeSystem::contract_mut(std::uint32_t id) noexcept {
  if (id == 0 || static_cast<std::size_t>(id) > contracts_.size()) {
    return nullptr;
  }
  return &contracts_[static_cast<std::size_t>(id - 1)];
}

const TradeContract* TradeSystem::contract(std::uint32_t id) const noexcept {
  if (id == 0 || static_cast<std::size_t>(id) > contracts_.size()) {
    return nullptr;
  }
  return &contracts_[static_cast<std::size_t>(id - 1)];
}

std::uint32_t TradeSystem::add_contract(const TradeContract& contract) {
  TradeContract stored = contract;
  stored.id = static_cast<std::uint32_t>(contracts_.size()) + 1;
  contracts_.push_back(stored);
  return contracts_.back().id;
}

bool TradeSystem::accept_contract(std::uint32_t id, Tick now, std::uint32_t deadline_days) {
  TradeContract* contract = contract_mut(id);
  if (contract == nullptr) {
    return false;
  }
  // Принять можно только открытый оффер: уже принятый/отклонённый/закрытый/
  // проваленный/истёкший контракт не переигрывается.
  if (contract->accepted || contract->declined || contract->completed || contract->claimed ||
      contract->failed) {
    return false;
  }
  if (contract->deadline != 0 && now >= contract->deadline) {
    return false; // оффер истёк
  }
  std::uint32_t days = deadline_days;
  if (contract->negotiated) {
    const std::uint32_t penalty = config_.negotiate_deadline_penalty_days;
    days = penalty >= days ? 0u : days - penalty; // минимум 0 дней
  }
  // Санитизация срока: дни не переполняют Tick (насыщение на максимуме).
  const std::uint64_t ticks =
      static_cast<std::uint64_t>(days) * static_cast<std::uint64_t>(kTradeTicksPerDay);
  const Tick max_tick = ~static_cast<Tick>(0);
  if (ticks > max_tick - now) {
    contract->deadline = max_tick;
  } else {
    contract->deadline = now + static_cast<Tick>(ticks);
  }
  contract->accepted = true;
  return true;
}

bool TradeSystem::decline_contract(std::uint32_t id) noexcept {
  TradeContract* contract = contract_mut(id);
  if (contract == nullptr) {
    return false;
  }
  // Отменить можно только открытый оффер: принятые и завершённые контракты
  // не отменяются, повторный отказ — false.
  if (contract->accepted || contract->declined || contract->completed || contract->claimed ||
      contract->failed) {
    return false;
  }
  contract->declined = true;
  return true;
}

bool TradeSystem::negotiate_contract(std::uint32_t id) {
  TradeContract* contract = contract_mut(id);
  if (contract == nullptr) {
    return false;
  }
  // Торг — ровно один раз и только по открытому офферу.
  if (contract->accepted || contract->declined || contract->completed || contract->claimed ||
      contract->failed || contract->negotiated) {
    return false;
  }
  float bonus = config_.negotiate_reward_bonus;
  if (!(bonus > 0.0f) || !std::isfinite(bonus)) {
    bonus = 0.0f; // отрицательные/NaN/inf -> без бонуса
  }
  const float boosted = static_cast<float>(contract->reward.count) * (1.0f + bonus);
  float rounded = std::ceil(boosted);
  if (!(rounded > 0.0f)) {
    rounded = 0.0f;
  }
  if (rounded > 255.0f) {
    rounded = 255.0f;
  }
  contract->reward.count = static_cast<std::uint8_t>(rounded);

  float cost = config_.negotiate_reputation_cost;
  if (!(cost > 0.0f) || !std::isfinite(cost)) {
    cost = 0.0f;
  }
  if (cost > 0.0f) {
    apply_reputation(contract->faction, -cost);
  }
  contract->negotiated = true;
  return true;
}

bool TradeSystem::advance_progress(std::uint32_t id, std::uint32_t units) {
  TradeContract* contract = contract_mut(id);
  if (contract == nullptr || contract->failed || contract->claimed || contract->completed ||
      contract->declined || !contract->accepted || contract->required == 0) {
    return false;
  }
  // Delivery нельзя закрыть «бумажно»: товар должен быть реально списан из
  // трюма прибывшего каравана (fulfill_contract выставляет goods_deducted).
  if (contract->kind == ContractKind::Delivery && !contract->goods_deducted) {
    return false;
  }
  const std::uint64_t next = static_cast<std::uint64_t>(contract->progress) + units;
  const std::uint64_t target = contract->required;
  if (next >= target) {
    contract->progress = contract->required;
    contract->completed = true;
    events_.push_back(TradeEvent{TradeEventKind::ContractCompleted, contract->linked_caravan,
                                 contract->id, contract->faction, 0});
    return true;
  }
  contract->progress = static_cast<std::uint32_t>(next);
  return false;
}

bool TradeSystem::claim(std::uint32_t id, ItemStack* out_reward) {
  TradeContract* contract = contract_mut(id);
  if (contract == nullptr || !contract->completed || contract->failed || contract->claimed ||
      contract->declined || !contract->accepted) {
    return false;
  }
  // Защита от «выполненного» Delivery без фактического списания товара.
  if (contract->kind == ContractKind::Delivery && !contract->goods_deducted) {
    return false;
  }
  contract->claimed = true;
  apply_reputation(contract->faction, contract->reward_reputation);
  if (out_reward != nullptr) {
    *out_reward = contract->reward;
  }
  return true;
}

float& TradeSystem::reputation_slot(FactionId faction) {
  const std::size_t need = static_cast<std::size_t>(faction) + 1;
  if (reputation_.size() < need) {
    reputation_.resize(need, 0.0f);
  }
  return reputation_[faction];
}

float TradeSystem::reputation(FactionId faction) const noexcept {
  const std::size_t index = static_cast<std::size_t>(faction);
  if (index >= reputation_.size()) {
    return 0.0f;
  }
  return reputation_[index];
}

void TradeSystem::set_reputation(FactionId faction, float value) {
  reputation_slot(faction) = clamp_reputation(value);
}

void TradeSystem::apply_reputation(FactionId faction, float delta) {
  if (delta == 0.0f) {
    return;
  }
  float& slot = reputation_slot(faction);
  slot = clamp_reputation(slot + delta);
}

void TradeSystem::fail_contract(TradeContract& contract, Tick now) {
  if (contract.failed || contract.claimed || contract.completed || contract.declined ||
      !contract.accepted) {
    return;
  }
  contract.failed = true;
  apply_reputation(contract.faction, -contract.penalty_reputation);
  events_.push_back(TradeEvent{TradeEventKind::ContractFailed, contract.linked_caravan, contract.id,
                               contract.faction, now});
}

void TradeSystem::update_world_pos(TradeCaravan& caravan, Tick now) noexcept {
  if (caravan.eta_tick <= caravan.depart_tick) {
    caravan.world_pos = caravan.route.destination;
    return;
  }
  if (now <= caravan.depart_tick) {
    caravan.world_pos = caravan.route.origin;
    return;
  }
  if (now >= caravan.eta_tick) {
    caravan.world_pos = caravan.route.destination;
    return;
  }
  const float total = static_cast<float>(caravan.eta_tick - caravan.depart_tick);
  const float done = static_cast<float>(now - caravan.depart_tick);
  const float t = done / total;
  caravan.world_pos.x = lerp_axis(caravan.route.origin.x, caravan.route.destination.x, t);
  caravan.world_pos.y = lerp_axis(caravan.route.origin.y, caravan.route.destination.y, t);
  caravan.world_pos.z = lerp_axis(caravan.route.origin.z, caravan.route.destination.z, t);
}

void TradeSystem::fulfill_contract(TradeCaravan& caravan) {
  if (caravan.linked_contract == 0) {
    return;
  }
  TradeContract* contract = contract_mut(caravan.linked_contract);
  if (contract == nullptr || contract->failed || contract->claimed || contract->completed ||
      contract->declined || !contract->accepted) {
    return;
  }
  if (contract->kind == ContractKind::Escort) {
    advance_progress(contract->id, 1);
    return;
  }
  if (contract->required == 0 || contract->progress >= contract->required) {
    return;
  }
  const std::uint32_t missing = contract->required - contract->progress;
  if (matching_units(caravan.cargo, contract->demand) < missing) {
    return; // недостаточно товара: контракт не выполняется и ничего не списывается
  }
  const std::uint32_t removed = deduct_cargo(caravan.cargo, contract->demand, missing);
  if (removed == 0) {
    return;
  }
  contract->goods_deducted = true;
  advance_progress(contract->id, removed);
}

void TradeSystem::begin_arrival(TradeCaravan& caravan, const PriceSource* prices, Tick now) {
  caravan.status = CaravanStatus::Arriving;
  caravan.arrival_tick = now;
  caravan.world_pos = caravan.route.destination;

  const Tick late_ticks = now > caravan.eta_tick ? now - caravan.eta_tick : 0;
  caravan.late_days = static_cast<std::uint32_t>(late_ticks / kTradeTicksPerDay);
  float factor = 1.0f - static_cast<float>(caravan.late_days) * config_.late_price_penalty;
  const float minimum = config_.min_late_price_factor > 0.0f ? config_.min_late_price_factor : 0.0f;
  if (factor < minimum) {
    factor = minimum;
  }
  if (factor > 1.0f) {
    factor = 1.0f;
  }
  caravan.price_factor = factor;

  // M46-ECON-01: опоздание бьёт по репутации ровно один раз — здесь, в момент
  // первого наблюдения прибытия. Штраф применяется только к каравану игрока:
  // у каравана должен быть контракт (linked_contract != 0), контракт должен
  // принадлежать той же фракции, что и караван, и указывать обратно на этот
  // караван (linked_caravan == caravan.id). Пустой/NPC-караван или чужой
  // контракт репутацию не меняет. Штраф линеен по дням и ограничен сверху,
  // чтобы одна очень поздняя доставка не обнуляла репутацию целиком.
  // Задержка достижима через delay_caravan (stall_days): на суточном шаге
  // late_days == stall_days. Без вызова delay_caravan в темпе main (ETA кратна
  // суткам) late_days == 0.
  const TradeContract* linked =
      caravan.linked_contract != 0 ? contract(caravan.linked_contract) : nullptr;
  const bool player_caravan = linked != nullptr && linked->linked_caravan == caravan.id &&
                              linked->faction == caravan.faction;
  // Двойной штраф «дедлайн + опоздание» не допускаем: если контракт уже
  // провален/закрыт или его дедлайн наступил к этому тику (fail_contract в
  // том же advance_day спишет penalty_reputation), штраф за опоздание
  // пропускается.
  const bool contract_open = linked != nullptr && linked->accepted && !linked->declined &&
                             !linked->failed && !linked->claimed && !linked->completed;
  const bool deadline_hit = linked != nullptr && linked->deadline != 0 && now >= linked->deadline;
  if (player_caravan && contract_open && !deadline_hit && caravan.late_days > 0u) {
    const float raw_penalty =
        static_cast<float>(caravan.late_days) * config_.late_reputation_penalty;
    const float cap =
        config_.max_late_reputation_penalty > 0.0f ? config_.max_late_reputation_penalty : 0.0f;
    const float penalty = raw_penalty < cap ? raw_penalty : cap;
    if (penalty > 0.0f) {
      apply_reputation(caravan.faction, -penalty);
    }
  }

  caravan.cargo_delivered = true;
  float value = 0.0f;
  for (const ItemStack& stack : caravan.cargo) {
    if (prices != nullptr) {
      value += prices->value_of(stack);
    }
  }
  caravan.delivered_value = value * factor;

  events_.push_back(TradeEvent{TradeEventKind::Arrived, caravan.id, caravan.linked_contract,
                               caravan.faction, now, caravan.delivered_value, caravan.late_days});
  if (caravan.late_days > 0) {
    events_.push_back(TradeEvent{TradeEventKind::Delayed, caravan.id, caravan.linked_contract,
                                 caravan.faction, now, caravan.price_factor, caravan.late_days});
  }

  fulfill_contract(caravan);
}

void TradeSystem::advance_phases(TradeCaravan& caravan, Tick now) {
  const Tick trading_at = caravan.arrival_tick + static_cast<Tick>(config_.arriving_ticks);
  const Tick leaving_at = trading_at + static_cast<Tick>(config_.trading_ticks);
  const Tick gone_at = leaving_at + static_cast<Tick>(config_.leaving_ticks);
  for (;;) {
    if (caravan.status == CaravanStatus::Arriving && now >= trading_at) {
      caravan.status = CaravanStatus::Trading;
      events_.push_back(TradeEvent{TradeEventKind::Trading, caravan.id, caravan.linked_contract,
                                   caravan.faction, now, caravan.delivered_value,
                                   caravan.late_days});
      continue;
    }
    if (caravan.status == CaravanStatus::Trading && now >= leaving_at) {
      caravan.status = CaravanStatus::Leaving;
      events_.push_back(TradeEvent{TradeEventKind::Leaving, caravan.id, caravan.linked_contract,
                                   caravan.faction, now, caravan.delivered_value,
                                   caravan.late_days});
      continue;
    }
    if (caravan.status == CaravanStatus::Leaving && now >= gone_at) {
      caravan.status = CaravanStatus::Gone;
      events_.push_back(TradeEvent{TradeEventKind::Gone, caravan.id, caravan.linked_contract,
                                   caravan.faction, now, caravan.delivered_value,
                                   caravan.late_days});
      continue;
    }
    break;
  }
}

void TradeSystem::rob(TradeCaravan& caravan, Tick now) {
  caravan.status = CaravanStatus::Robbed;
  caravan.cargo_delivered = false;
  caravan.delivered_value = 0.0f;
  caravan.cargo.clear();

  events_.push_back(TradeEvent{TradeEventKind::Robbed, caravan.id, caravan.linked_contract,
                               caravan.faction, now});

  if (caravan.linked_contract != 0) {
    TradeContract* contract = contract_mut(caravan.linked_contract);
    if (contract != nullptr &&
        (contract->kind == ContractKind::Delivery || contract->kind == ContractKind::Escort)) {
      fail_contract(*contract, now);
    }
  }
}

void TradeSystem::advance_day(Tick now, const PriceSource* prices) {
  for (TradeCaravan& caravan : caravans_) {
    if (caravan.status == CaravanStatus::EnRoute) {
      const Tick stall_ticks =
          static_cast<Tick>(caravan.stall_days) * static_cast<Tick>(kTradeTicksPerDay);
      if (caravan.eta_tick + stall_ticks <= now) {
        begin_arrival(caravan, prices, now);
      } else {
        update_world_pos(caravan, now);
        if (rng_.next_float() < robbery_chance(caravan)) {
          rob(caravan, now);
        }
      }
    }
    advance_phases(caravan, now);
  }

  for (TradeContract& contract : contracts_) {
    if (contract.failed || contract.completed || contract.claimed || contract.declined) {
      continue;
    }
    if (contract.deadline == 0 || now < contract.deadline) {
      continue;
    }
    if (!contract.accepted) {
      // Истёкший неакцептированный оффер просто исчезает: без штрафа
      // репутации и без события ContractFailed (M47-ECON-TRADE-01/D-014).
      contract.declined = true;
      continue;
    }
    fail_contract(contract, now);
  }
}

} // namespace trade
} // namespace nd
