#pragma once

// ---------------------------------------------------------------------------
// src/sim/relations/relationship_graph.hpp — граф отношений (M5-REL-01).
//
// Зона: src/sim/relations/** (AGENTS.md §2). Контракт: edge-тип Relationship
// объявлен в include/contracts/entities.hpp; этот заголовок — внутренний API
// модуля sim для социальных подсистем, мыслей и правосудия.
//
// Модель (docs/SPEC.md §6.5):
//   * граф РАЗРЕЖЕННЫЙ: у каждой сущности не больше kMaxEdgesPerEntity = 32
//     активных исходящих связей; полная матрица N x N не хранится;
//   * `opinion` — целое -100..100 (add/update/adjust всегда зажимают);
//   * `flags` — маска relation_flags (друг, любовник, соперник, обида);
//   * ребро одностороннее: add(a, b) НЕ создаёт b -> a. Взаимность — это два
//     независимых ребра (или add_symmetric / reciprocal social event);
//   * decay() за игровой день тянет мнение к 0; флаги при этом сохраняются,
//     потому что связь остаётся в истории, но остывает;
//   * социальные события (разговор/помощь/спор/драка) — чистые функции над
//     графом: никакого глобального состояния, никаких скрытых таймеров.
//
// Хранение: плотный массив узлов (Node = 32 ребра + count) и собственная
// открытая хеш-таблица RawEntity -> слот. std-хеш в горячих путях запрещён
// (docs/PERFORMANCE.md §10); 1000 жителей x 32 ребра = 32k рёбер укладываются
// в единицы миллисекунд и сотни килобайт.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/entities.hpp"

namespace nd {

// Сырое значение EntityId для хранения в графе и хеш-таблице. EnTT владеет
// generation-битами; сравниваем и сортируем по стабильному числу, а не по
// структуре handle.
using RawEntity = std::uint32_t;

// Битовая маска Relationship::flags. Значения стабильны для save/replay.
namespace relation_flags {
inline constexpr std::uint8_t kNone = 0u;
inline constexpr std::uint8_t kFriend = 1u << 0;
inline constexpr std::uint8_t kLover = 1u << 1;
inline constexpr std::uint8_t kRival = 1u << 2;
inline constexpr std::uint8_t kGrudge = 1u << 3;
inline constexpr std::uint8_t kAll = kFriend | kLover | kRival | kGrudge;
} // namespace relation_flags

constexpr bool has_relation_flag(std::uint8_t flags, std::uint8_t flag) noexcept {
  return (flags & flag) == flag;
}

// Порог, при котором социальное событие само ставит флаг. Явные add/update
// флаги не пересчитывают: вызывающая сторона владеет политикой отношений.
inline constexpr int kFriendOpinion = 25;
inline constexpr int kRivalOpinion = -25;
inline constexpr int kGrudgeOpinion = -50;

// Один игровой день: мнение полностью остывает к 0, если его не поддержали
// (docs/SPEC.md §6.5: связь сверх 32 активных рёбер остаётся историей, а не
// пересчитывается каждый тик).
inline constexpr int kOpinionDecayPerDay = 100;

// Социальное взаимодействие (docs/SPEC.md §6.5). Без глобального состояния.
enum class SocialEvent : std::uint8_t {
  Talk = 0,     // разговор
  Help = 1,     // помощь
  Argument = 2, // спор
  Fight = 3,    // драка
  Count = 4,
};

struct SocialEffect {
  std::int16_t opinion_delta = 0; // до умножения на intensity
  std::uint8_t clear_flags = 0;   // что событие снимает сразу
};

constexpr SocialEffect social_effect(SocialEvent event) noexcept {
  switch (event) {
  case SocialEvent::Talk:
    return {5, relation_flags::kNone};
  case SocialEvent::Help:
    return {10, relation_flags::kNone};
  case SocialEvent::Argument:
    return {-10, relation_flags::kNone};
  case SocialEvent::Fight:
    return {-25, relation_flags::kFriend};
  case SocialEvent::Count:
    break;
  }
  return {};
}

// Разреженный граф отношений. Копируется и перемещается как обычный value-type
// (векторы владеют памятью, ручных указателей нет).
class RelationshipGraph {
public:
  static constexpr std::size_t kMaxEdgesPerEntity = 32;
  static constexpr int kMinOpinion = -100;
  static constexpr int kMaxOpinion = 100;

  RelationshipGraph() = default;

  // --- рёбра -------------------------------------------------------------
  // add() создаёт ребро a -> b. false: a == b, kNoEntity, ребро уже есть или
  // у `a` уже 32 активных связи. opinion зажимается в -100..100.
  bool add(EntityId a, EntityId b, int opinion = 0, std::uint8_t flags = 0);

  // add_symmetric() создаёт оба ребра атомарно: если хотя бы одно нельзя
  // поставить (нет места/уже есть), не меняется ничего.
  bool add_symmetric(EntityId a, EntityId b, int opinion = 0, std::uint8_t flags = 0);

  // update() меняет существующее ребро; отсутствующее — false.
  bool update(EntityId a, EntityId b, int opinion, std::uint8_t flags);

  // set_opinion()/adjust_opinion() создают ребро при необходимости (upsert) и
  // всегда зажимают результат в -100..100. adjust с отсутствующим ребром
  // начинает с 0.
  bool set_opinion(EntityId a, EntityId b, int opinion);
  bool adjust_opinion(EntityId a, EntityId b, int delta);

  // Флаги: set заменяет маску, add/clear — побитовые операции. Работают только
  // с существующим ребром (иначе false), чтобы не плодить связи побочным
  // эффектом.
  bool set_flags(EntityId a, EntityId b, std::uint8_t flags);
  bool add_flags(EntityId a, EntityId b, std::uint8_t flags);
  bool clear_flags(EntityId a, EntityId b, std::uint8_t flags);

  // remove() удаляет исходящее ребро a -> b (обратное не трогает).
  bool remove(EntityId a, EntityId b);

  // --- чтение ------------------------------------------------------------
  bool has(EntityId a, EntityId b) const;
  int opinion(EntityId a, EntityId b) const; // 0, если ребра нет
  std::uint8_t flags(EntityId a, EntityId b) const;

  // Указатель на ребро или nullptr; валиден до следующей мутации графа.
  const Relationship* find(EntityId a, EntityId b) const;

  std::size_t degree(EntityId a) const;
  // entity_count — узлы, созданные под сущности. remove() чистит рёбра, но
  // оставляет пустой узел: открытая адресация без tombstone'ов.
  std::size_t entity_count() const noexcept {
    return nodes_.size();
  }
  std::size_t edge_count() const noexcept {
    return edge_count_;
  }

  // top() — до `n` лучших связей по убыванию opinion. При равном мнении
  // порядок детерминированный: по возрастанию сырого EntityId. `out`
  // очищается; capacity переиспользуется.
  void top(EntityId a, std::size_t n, std::vector<Relationship>& out) const;
  std::vector<Relationship> top(EntityId a, std::size_t n) const;

  // --- старение ----------------------------------------------------------
  // decay(amount) уменьшает |opinion| каждого ребра на amount (не ниже 0);
  // знак сохраняется, флаги и сами рёбра остаются. amount <= 0 — no-op.
  void decay(int amount_per_day = kOpinionDecayPerDay);
  // decay_days(days) — days последовательных дней старения; days <= 0 — no-op.
  void decay_days(int days, int amount_per_day = kOpinionDecayPerDay);

  // --- обслуживание ------------------------------------------------------
  void clear() noexcept;
  // Оценка owned-памяти (узлы + хеш-таблица), байты. Для тестов масштаба.
  std::size_t memory_bytes() const noexcept;

private:
  struct Node {
    RawEntity key = 0;
    std::uint8_t count = 0;
    std::array<Relationship, kMaxEdgesPerEntity> edges{};
  };

  static constexpr std::uint32_t kEmptySlot = 0xFFFFFFFFu;

  Node* find_node(EntityId a);
  const Node* find_node(EntityId a) const;
  Node* ensure_node(EntityId a);
  // Возвращает ребро a -> b, создавая его при необходимости; nullptr — invalid
  // аргументы или у `a` уже 32 связи.
  Relationship* ensure_edge(EntityId a, EntityId b);
  Relationship* find_edge(Node& node, EntityId b);
  const Relationship* find_edge(const Node& node, EntityId b) const;
  bool can_add(EntityId a, EntityId b) const;
  void rehash(std::size_t capacity);
  void insert_slot(RawEntity key, std::uint32_t slot);

  std::vector<Node> nodes_;
  std::vector<std::uint32_t> table_; // открытая адресация: RawEntity -> slot
  std::size_t edge_count_ = 0;
};

// Применяет социальное событие к ребру actor -> target:
//   * мнение меняется на social_effect(event).opinion_delta * intensity;
//   * при достижении порогов выставляются kFriend / kRival / kGrudge;
//   * clear_flags события (драка снимает kFriend) применяются сразу;
//   * reciprocal == true повторяет то же для target -> actor, false оставляет
//     связь односторонней.
// intensity <= 0, actor == target, kNoEntity — false без изменений.
// При нехватке места в графе возвращает false; уже записанное направление
// сохраняется (best-effort по направлениям, без откатов).
bool apply_social_event(RelationshipGraph& graph, SocialEvent event, EntityId actor,
                        EntityId target, int intensity = 1, bool reciprocal = true);

} // namespace nd
