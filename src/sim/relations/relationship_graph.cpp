// src/sim/relations/relationship_graph.cpp — реализация графа отношений
// (M5-REL-01).
//
// Зона: src/sim/relations/**. Контрактный edge-тип: contracts/entities.hpp
// (Relationship). Устройство и инварианты — в relationship_graph.hpp.
//
// Почему своя хеш-таблица: docs/PERFORMANCE.md §10 запрещает std-хеш в горячем
// пути, а граф опрашивается мыслями, правосудием и системами настроения.
// Открытая адресация без tombstone'ов безопасна, потому что узлы не удаляются:
// remove() чистит рёбра, но оставляет компактный пустой узел. Для поселения
// это сотни-тысячи жителей, а не поток транзиентных сущностей.

#include "relationship_graph.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace nd {

namespace {

RawEntity raw_entity(EntityId e) noexcept {
  return static_cast<RawEntity>(e);
}

// splitmix64-финализатор: сырые EntityId почти подряд, поэтому идентичность
// как хеш дала бы кластеризацию. Соль фиксированная — граф детерминирован.
std::size_t hash_raw(RawEntity raw) noexcept {
  std::uint64_t x = static_cast<std::uint64_t>(raw) + 0x9E3779B97F4A7C15ull;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
  x ^= x >> 31;
  return static_cast<std::size_t>(x);
}

int clamp_opinion(int value) noexcept {
  if (value < RelationshipGraph::kMinOpinion) {
    return RelationshipGraph::kMinOpinion;
  }
  if (value > RelationshipGraph::kMaxOpinion) {
    return RelationshipGraph::kMaxOpinion;
  }
  return value;
}

std::int16_t to_opinion(int value) noexcept {
  return static_cast<std::int16_t>(clamp_opinion(value));
}

// Вес воспоминания всегда 1..100: 0 означает «забыто» и не хранится.
int clamp_memory_weight(int value) noexcept {
  if (value <= 0) {
    return 0;
  }
  return value > kMaxMemoryWeight ? kMaxMemoryWeight : value;
}

// Порядок top(): сначала больше opinion, при равенстве — меньший сырой id.
bool closer_than(const Relationship& lhs, const Relationship& rhs) noexcept {
  if (lhs.opinion != rhs.opinion) {
    return lhs.opinion > rhs.opinion;
  }
  return raw_entity(lhs.other) < raw_entity(rhs.other);
}

void apply_event_flags(RelationshipGraph& graph, SocialEvent event, EntityId a, EntityId b) {
  const SocialEffect effect = social_effect(event);
  if (effect.clear_flags != relation_flags::kNone) {
    graph.clear_flags(a, b, effect.clear_flags);
  }

  const int opinion = graph.opinion(a, b);
  if (opinion >= kFriendOpinion) {
    graph.add_flags(a, b, relation_flags::kFriend);
  }
  if (opinion <= kRivalOpinion) {
    graph.add_flags(a, b, relation_flags::kRival);
  }
  if (opinion <= kGrudgeOpinion) {
    graph.add_flags(a, b, relation_flags::kGrudge);
  }
}

bool apply_one_way(RelationshipGraph& graph, SocialEvent event, EntityId from, EntityId to,
                   int delta, Tick tick) {
  if (!graph.adjust_opinion(from, to, delta)) {
    return false;
  }
  apply_event_flags(graph, event, from, to);
  // Вес памяти — сила самого события, а не фактическая дельта после клампа:
  // драка при opinion -90 всё равно запоминается как сильное событие.
  const int weight = delta < 0 ? -delta : delta;
  graph.record_memory(from, to, event, tick, weight);
  return true;
}

} // namespace

RelationshipGraph::Node* RelationshipGraph::find_node(EntityId a) {
  if (table_.empty()) {
    return nullptr;
  }
  const std::size_t mask = table_.size() - 1;
  const RawEntity key = raw_entity(a);
  std::size_t i = hash_raw(key) & mask;
  for (;;) {
    const std::uint32_t slot = table_[i];
    if (slot == kEmptySlot) {
      return nullptr;
    }
    if (nodes_[slot].key == key) {
      return &nodes_[slot];
    }
    i = (i + 1) & mask;
  }
}

const RelationshipGraph::Node* RelationshipGraph::find_node(EntityId a) const {
  if (table_.empty()) {
    return nullptr;
  }
  const std::size_t mask = table_.size() - 1;
  const RawEntity key = raw_entity(a);
  std::size_t i = hash_raw(key) & mask;
  for (;;) {
    const std::uint32_t slot = table_[i];
    if (slot == kEmptySlot) {
      return nullptr;
    }
    if (nodes_[slot].key == key) {
      return &nodes_[slot];
    }
    i = (i + 1) & mask;
  }
}

RelationshipGraph::Node* RelationshipGraph::ensure_node(EntityId a) {
  if (Node* existing = find_node(a)) {
    return existing;
  }
  if (table_.empty()) {
    rehash(16);
  } else if ((nodes_.size() + 1) * 4 >= table_.size() * 3) {
    rehash(table_.size() * 2);
  }
  nodes_.push_back(Node{});
  Node& node = nodes_.back();
  node.key = raw_entity(a);
  insert_slot(node.key, static_cast<std::uint32_t>(nodes_.size() - 1));
  return &node;
}

Relationship* RelationshipGraph::ensure_edge(EntityId a, EntityId b) {
  if (a == kNoEntity || b == kNoEntity || a == b) {
    return nullptr;
  }
  Node* node = find_node(a);
  if (node == nullptr) {
    if (!can_add(a, b)) {
      return nullptr;
    }
    node = ensure_node(a);
    node->edges[0] = Relationship{b, 0, relation_flags::kNone};
    node->count = 1;
    ++edge_count_;
    return &node->edges[0];
  }
  if (Relationship* edge = find_edge(*node, b)) {
    return edge;
  }
  if (node->count >= kMaxEdgesPerEntity) {
    return nullptr;
  }
  Relationship* edge = &node->edges[node->count];
  *edge = Relationship{b, 0, relation_flags::kNone};
  ++node->count;
  ++edge_count_;
  return edge;
}

Relationship* RelationshipGraph::find_edge(Node& node, EntityId b) {
  const RawEntity key = raw_entity(b);
  for (std::uint8_t i = 0; i < node.count; ++i) {
    if (raw_entity(node.edges[i].other) == key) {
      return &node.edges[i];
    }
  }
  return nullptr;
}

const Relationship* RelationshipGraph::find_edge(const Node& node, EntityId b) const {
  const RawEntity key = raw_entity(b);
  for (std::uint8_t i = 0; i < node.count; ++i) {
    if (raw_entity(node.edges[i].other) == key) {
      return &node.edges[i];
    }
  }
  return nullptr;
}

bool RelationshipGraph::can_add(EntityId a, EntityId b) const {
  if (a == kNoEntity || b == kNoEntity || a == b) {
    return false;
  }
  const Node* node = find_node(a);
  if (node == nullptr) {
    return true;
  }
  if (node->count >= kMaxEdgesPerEntity) {
    return false;
  }
  return find_edge(*node, b) == nullptr;
}

bool RelationshipGraph::add(EntityId a, EntityId b, int opinion, std::uint8_t flags) {
  if (!can_add(a, b)) {
    return false;
  }
  Node* node = ensure_node(a);
  node->edges[node->count] = Relationship{b, to_opinion(opinion), flags};
  ++node->count;
  ++edge_count_;
  return true;
}

bool RelationshipGraph::add_symmetric(EntityId a, EntityId b, int opinion, std::uint8_t flags) {
  if (!can_add(a, b) || !can_add(b, a)) {
    return false;
  }
  // Оба can_add() прошли, значит add() не может отказать по вместимости.
  const bool forward = add(a, b, opinion, flags);
  const bool backward = add(b, a, opinion, flags);
  return forward && backward;
}

bool RelationshipGraph::update(EntityId a, EntityId b, int opinion, std::uint8_t flags) {
  Relationship* edge = nullptr;
  if (Node* node = find_node(a)) {
    edge = find_edge(*node, b);
  }
  if (edge == nullptr) {
    return false;
  }
  edge->opinion = to_opinion(opinion);
  edge->flags = flags;
  return true;
}

bool RelationshipGraph::set_opinion(EntityId a, EntityId b, int opinion) {
  Relationship* edge = ensure_edge(a, b);
  if (edge == nullptr) {
    return false;
  }
  edge->opinion = to_opinion(opinion);
  return true;
}

bool RelationshipGraph::adjust_opinion(EntityId a, EntityId b, int delta) {
  Relationship* edge = ensure_edge(a, b);
  if (edge == nullptr) {
    return false;
  }
  edge->opinion = to_opinion(static_cast<int>(edge->opinion) + delta);
  return true;
}

bool RelationshipGraph::set_flags(EntityId a, EntityId b, std::uint8_t flags) {
  Relationship* edge = nullptr;
  if (Node* node = find_node(a)) {
    edge = find_edge(*node, b);
  }
  if (edge == nullptr) {
    return false;
  }
  edge->flags = flags;
  return true;
}

bool RelationshipGraph::add_flags(EntityId a, EntityId b, std::uint8_t flags) {
  Relationship* edge = nullptr;
  if (Node* node = find_node(a)) {
    edge = find_edge(*node, b);
  }
  if (edge == nullptr) {
    return false;
  }
  edge->flags = static_cast<std::uint8_t>(edge->flags | flags);
  return true;
}

bool RelationshipGraph::clear_flags(EntityId a, EntityId b, std::uint8_t flags) {
  Relationship* edge = nullptr;
  if (Node* node = find_node(a)) {
    edge = find_edge(*node, b);
  }
  if (edge == nullptr) {
    return false;
  }
  edge->flags = static_cast<std::uint8_t>(edge->flags & static_cast<std::uint8_t>(~flags));
  return true;
}

bool RelationshipGraph::remove(EntityId a, EntityId b) {
  Node* node = find_node(a);
  if (node == nullptr) {
    return false;
  }
  const RawEntity key = raw_entity(b);
  for (std::uint8_t i = 0; i < node->count; ++i) {
    if (raw_entity(node->edges[i].other) == key) {
      // Сохраняем плотность префикса: сдвигаем хвост на один слот.
      for (std::uint8_t j = i; j + 1 < node->count; ++j) {
        node->edges[j] = node->edges[j + 1];
      }
      --node->count;
      node->edges[node->count] = Relationship{};
      --edge_count_;
      return true;
    }
  }
  return false;
}

bool RelationshipGraph::record_memory(EntityId a, EntityId other, SocialEvent event, Tick tick,
                                      int weight) {
  if (a == kNoEntity || other == kNoEntity || a == other || event == SocialEvent::Count) {
    return false;
  }
  if (clamp_memory_weight(weight) == 0) {
    return false;
  }

  Node* node = find_node(a);
  if (node == nullptr) {
    node = ensure_node(a);
  }
  return store_memory(*node, other, event, tick, weight);
}

bool RelationshipGraph::store_memory(Node& node, EntityId other, SocialEvent event, Tick tick,
                                     int weight) {
  const int clamped = clamp_memory_weight(weight);
  if (clamped == 0 || event == SocialEvent::Count) {
    return false;
  }

  // Повторное событие с тем же участником обновляет запись: иначе болтовня
  // вытеснила бы из ограниченной памяти действительно важные события.
  const RawEntity key = raw_entity(other);
  for (std::uint8_t i = 0; i < node.memory_count; ++i) {
    RelationMemory& memory = node.memories[i];
    if (raw_entity(memory.other) != key) {
      continue;
    }
    if (clamped > static_cast<int>(memory.weight)) {
      memory.weight = static_cast<std::int16_t>(clamped);
    }
    memory.event = event;
    memory.tick = tick;
    return true;
  }

  std::uint8_t slot = node.memory_count;
  if (node.memory_count < kMaxMemoriesPerEntity) {
    ++node.memory_count;
  } else {
    // Вытесняем самое слабое; при равенстве — самое старое, затем меньший
    // индекс. Сравнение только по хранимым полям, поэтому детерминировано.
    slot = 0;
    for (std::uint8_t i = 1; i < node.memory_count; ++i) {
      const RelationMemory& candidate = node.memories[i];
      const RelationMemory& victim = node.memories[slot];
      if (candidate.weight < victim.weight ||
          (candidate.weight == victim.weight && candidate.tick < victim.tick)) {
        slot = i;
      }
    }
  }

  node.memories[slot] = RelationMemory{other, static_cast<std::int16_t>(clamped), tick, event};
  return true;
}

std::size_t RelationshipGraph::memory_count(EntityId a) const {
  const Node* node = find_node(a);
  return node != nullptr ? static_cast<std::size_t>(node->memory_count) : 0;
}

std::size_t RelationshipGraph::memory_entries() const noexcept {
  std::size_t total = 0;
  for (const Node& node : nodes_) {
    total += node.memory_count;
  }
  return total;
}

const RelationMemory* RelationshipGraph::memories(EntityId a) const {
  const Node* node = find_node(a);
  if (node == nullptr || node->memory_count == 0) {
    return nullptr;
  }
  return node->memories.data();
}

void RelationshipGraph::decay_memory(int amount) {
  if (amount <= 0) {
    return;
  }
  for (Node& node : nodes_) {
    std::uint8_t write = 0;
    for (std::uint8_t read = 0; read < node.memory_count; ++read) {
      const int weight = static_cast<int>(node.memories[read].weight) - amount;
      if (weight <= 0) {
        continue; // воспоминание забыто
      }
      if (write != read) {
        node.memories[write] = node.memories[read];
      }
      node.memories[write].weight = static_cast<std::int16_t>(weight);
      ++write;
    }
    for (std::uint8_t i = write; i < node.memory_count; ++i) {
      node.memories[i] = RelationMemory{};
    }
    node.memory_count = write;
  }
}

RelationTier RelationshipGraph::tier(EntityId a, EntityId b) const {
  return relation_tier(opinion(a, b));
}

bool RelationshipGraph::has(EntityId a, EntityId b) const {
  return find(a, b) != nullptr;
}

int RelationshipGraph::opinion(EntityId a, EntityId b) const {
  const Relationship* edge = find(a, b);
  return edge != nullptr ? static_cast<int>(edge->opinion) : 0;
}

std::uint8_t RelationshipGraph::flags(EntityId a, EntityId b) const {
  const Relationship* edge = find(a, b);
  return edge != nullptr ? edge->flags : relation_flags::kNone;
}

const Relationship* RelationshipGraph::find(EntityId a, EntityId b) const {
  const Node* node = find_node(a);
  return node != nullptr ? find_edge(*node, b) : nullptr;
}

std::size_t RelationshipGraph::degree(EntityId a) const {
  const Node* node = find_node(a);
  return node != nullptr ? static_cast<std::size_t>(node->count) : 0;
}

void RelationshipGraph::top(EntityId a, std::size_t n, std::vector<Relationship>& out) const {
  out.clear();
  if (n == 0) {
    return;
  }
  const Node* node = find_node(a);
  if (node == nullptr) {
    return;
  }
  const std::size_t count = static_cast<std::size_t>(node->count);
  out.assign(node->edges.begin(), node->edges.begin() + static_cast<std::ptrdiff_t>(count));
  std::sort(out.begin(), out.end(), closer_than);
  if (out.size() > n) {
    out.resize(n);
  }
}

std::vector<Relationship> RelationshipGraph::top(EntityId a, std::size_t n) const {
  std::vector<Relationship> out;
  top(a, n, out);
  return out;
}

void RelationshipGraph::decay(int amount_per_day, int memory_per_day) {
  if (amount_per_day <= 0) {
    return;
  }
  for (Node& node : nodes_) {
    for (std::uint8_t i = 0; i < node.count; ++i) {
      const int opinion = static_cast<int>(node.edges[i].opinion);
      if (opinion > 0) {
        node.edges[i].opinion =
            static_cast<std::int16_t>(opinion > amount_per_day ? opinion - amount_per_day : 0);
      } else if (opinion < 0) {
        node.edges[i].opinion =
            static_cast<std::int16_t>(opinion < -amount_per_day ? opinion + amount_per_day : 0);
      }
    }
  }
  decay_memory(memory_per_day);
}

void RelationshipGraph::decay_days(int days, int amount_per_day, int memory_per_day) {
  if (days <= 0 || amount_per_day <= 0) {
    return;
  }
  for (int day = 0; day < days; ++day) {
    decay(amount_per_day, memory_per_day);
  }
}

void RelationshipGraph::clear() noexcept {
  nodes_.clear();
  table_.clear();
  edge_count_ = 0;
}

std::size_t RelationshipGraph::memory_bytes() const noexcept {
  return nodes_.capacity() * sizeof(Node) + table_.capacity() * sizeof(std::uint32_t);
}

void RelationshipGraph::rehash(std::size_t capacity) {
  std::size_t target = 16;
  while (target < capacity) {
    target *= 2;
  }
  std::vector<std::uint32_t> fresh(target, kEmptySlot);
  table_.swap(fresh);
  for (std::size_t slot = 0; slot < nodes_.size(); ++slot) {
    insert_slot(nodes_[slot].key, static_cast<std::uint32_t>(slot));
  }
}

void RelationshipGraph::insert_slot(RawEntity key, std::uint32_t slot) {
  const std::size_t mask = table_.size() - 1;
  std::size_t i = hash_raw(key) & mask;
  while (table_[i] != kEmptySlot) {
    i = (i + 1) & mask;
  }
  table_[i] = slot;
}

bool apply_social_event(RelationshipGraph& graph, SocialEvent event, EntityId actor,
                        EntityId target, int intensity, bool reciprocal, Tick tick) {
  if (event == SocialEvent::Count || actor == kNoEntity || target == kNoEntity || actor == target ||
      intensity <= 0) {
    return false;
  }

  // Верхняя граница защищает от переполнения int и от «мега-события» из бага
  // вызывающей стороны; сила события дальше 100 шагов не имеет смысла.
  const int steps = std::min(intensity, 100);
  const int delta = static_cast<int>(social_effect(event).opinion_delta) * steps;

  const bool forward = apply_one_way(graph, event, actor, target, delta, tick);
  if (!forward || !reciprocal) {
    return forward;
  }
  return apply_one_way(graph, event, target, actor, delta, tick);
}

SocialEffect apply_social_event(RelationshipGraph& graph, EntityId a, EntityId b, SocialEvent event,
                                int intensity) {
  SocialEffect result{};
  if (event == SocialEvent::Count || a == kNoEntity || b == kNoEntity || a == b || intensity <= 0) {
    return result;
  }

  // Верхняя граница — как в reciprocal-варианте: больше 100 шагов силы у
  // события не бывает, и это защищает от переполнения int.
  const int steps = std::min(intensity, 100);
  const SocialEffect effect = social_effect(event);
  const int delta = static_cast<int>(effect.opinion_delta) * steps;
  result.opinion_delta = static_cast<std::int16_t>(delta);
  result.clear_flags = effect.clear_flags;

  // Один поиск узла на всё событие: adjust_opinion + flags + record_memory по
  // отдельности сделали бы 5–7 хеш-проб в горячем пути (100k событий).
  RelationshipGraph::Node* node = graph.find_node(a);
  if (node == nullptr) {
    node = graph.ensure_node(a);
  }
  Relationship* edge = graph.find_edge(*node, b);
  if (edge == nullptr) {
    if (node->count >= RelationshipGraph::kMaxEdgesPerEntity) {
      return SocialEffect{};
    }
    edge = &node->edges[node->count];
    *edge = Relationship{b, 0, relation_flags::kNone};
    ++node->count;
    ++graph.edge_count_;
  }

  edge->opinion = to_opinion(static_cast<int>(edge->opinion) + delta);
  if (effect.clear_flags != relation_flags::kNone) {
    edge->flags =
        static_cast<std::uint8_t>(edge->flags & static_cast<std::uint8_t>(~effect.clear_flags));
  }
  const int opinion = static_cast<int>(edge->opinion);
  if (opinion >= kFriendOpinion) {
    edge->flags = static_cast<std::uint8_t>(edge->flags | relation_flags::kFriend);
  }
  if (opinion <= kRivalOpinion) {
    edge->flags = static_cast<std::uint8_t>(edge->flags | relation_flags::kRival);
  }
  if (opinion <= kGrudgeOpinion) {
    edge->flags = static_cast<std::uint8_t>(edge->flags | relation_flags::kGrudge);
  }

  const int weight = delta < 0 ? -delta : delta;
  graph.store_memory(*node, b, event, 0, weight);
  return result;
}

void tick_decay(RelationshipGraph& graph, Tick now, std::uint32_t forget_after) {
  for (RelationshipGraph::Node& node : graph.nodes_) {
    for (std::uint8_t i = 0; i < node.count; ++i) {
      Relationship& edge = node.edges[i];
      const int opinion = static_cast<int>(edge.opinion);
      if (opinion > kTickOpinionDecay) {
        edge.opinion = static_cast<std::int16_t>(opinion - kTickOpinionDecay);
      } else if (opinion > 0) {
        edge.opinion = 0;
      } else if (opinion < -kTickOpinionDecay) {
        edge.opinion = static_cast<std::int16_t>(opinion + kTickOpinionDecay);
      } else if (opinion < 0) {
        edge.opinion = 0;
      }

      std::uint8_t clear = relation_flags::kNone;
      const int current = static_cast<int>(edge.opinion);
      if (current < kFriendOpinion) {
        clear = static_cast<std::uint8_t>(clear | relation_flags::kFriend);
      }
      if (current > kRivalOpinion) {
        clear = static_cast<std::uint8_t>(clear | relation_flags::kRival);
      }
      if (current > kGrudgeOpinion) {
        clear = static_cast<std::uint8_t>(clear | relation_flags::kGrudge);
      }
      if (clear != relation_flags::kNone) {
        edge.flags = static_cast<std::uint8_t>(edge.flags & static_cast<std::uint8_t>(~clear));
      }
    }

    std::uint8_t write = 0;
    for (std::uint8_t read = 0; read < node.memory_count; ++read) {
      RelationMemory memory = node.memories[read];
      const int weight = static_cast<int>(memory.weight) - kTickMemoryDecay;
      if (weight <= 0) {
        continue; // воспоминание полностью остыло
      }
      memory.weight = static_cast<std::int16_t>(weight);
      const bool aged = now > memory.tick && (now - memory.tick) >= forget_after;
      if (aged && weight <= kWeakMemoryWeight) {
        continue; // старое и слабое забывается
      }
      node.memories[write] = memory;
      ++write;
    }
    for (std::uint8_t i = write; i < node.memory_count; ++i) {
      node.memories[i] = RelationMemory{};
    }
    node.memory_count = write;
  }
}

} // namespace nd
