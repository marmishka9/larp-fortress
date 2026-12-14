#pragma once

// ---------------------------------------------------------------------------
// src/sim/relations/relationship_graph.hpp — граф отношений (M5-REL-01/02).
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
//     поэтому и tier(a, b), и память событий не симметричны по построению;
//   * decay() за игровой день тянет мнение к 0; флаги при этом сохраняются,
//     потому что связь остаётся в истории, но остывает;
//   * социальные события (разговор/помощь/спор/драка) — чистые функции над
//     графом: никакого глобального состояния, никаких скрытых таймеров.
//
// M5-REL-02 добавляет:
//   * детерминированную память событий: у сущности не больше
//     kMaxMemoriesPerEntity воспоминаний, каждое — с весом 0..100 и тиком;
//     повторное событие с тем же `other` обновляет запись, а не плодит новую;
//     при переполнении вытесняется САМОЕ СЛАБОЕ воспоминание (при равенстве —
//     самое старое, затем с меньшим индексом) — порядок не зависит от времени
//     вызова и адресов памяти;
//   * память угасает вместе с мнением (decay / decay_memory), обнулённые
//     записи удаляются компакцией с сохранением порядка;
//   * уровни отношения (RelationTier) вычисляются из текущего opinion:
//     враг <= -75, соперник <= -25, друг >= +25, иначе нейтрально. Пороги —
//     стабильные constexpr-константы, угасание их не сдвигает.
//
// Хранение: плотный массив узлов (Node = 32 ребра + 8 воспоминаний + count) и
// собственная открытая хеш-таблица RawEntity -> слот. std-хеш в горячих путях
// запрещён (docs/PERFORMANCE.md §10); 1000 жителей x 32 ребра = 32k рёбер
// укладываются в единицы миллисекунд и сотни килобайт.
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
// Враг — более глубокий уровень, чем соперник/обида. Порог constexpr и не
// зависит от угасания: tier() пересчитывается из текущего opinion на лету.
inline constexpr int kEnemyOpinion = -75;

// Один игровой день: мнение полностью остывает к 0, если его не поддержали
// (docs/SPEC.md §6.5: связь сверх 32 активных рёбер остаётся историей, а не
// пересчитывается каждый тик).
inline constexpr int kOpinionDecayPerDay = 100;
// Память остывает медленнее мнения: сильное событие помнится несколько дней.
inline constexpr int kMemoryDecayPerDay = 25;

// M30-REL-02: тиковое (не дневное) старение — малая скорость, чтобы отношения
// менялись плавно между дневными пересчётами. Слабая и старая память
// забывается в tick_decay().
inline constexpr int kTickOpinionDecay = 1;
inline constexpr int kTickMemoryDecay = 1;
inline constexpr int kWeakMemoryWeight = 25;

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

// Уровень отношения по текущему opinion. Границы: <= -75 враг, <= -25
// соперник, >= +25 друг, остальное нейтрально. Уровни односторонние: при
// асимметричных мнениях tier(a, b) и tier(b, a) различаются.
enum class RelationTier : std::uint8_t {
  Enemy = 0,
  Rival = 1,
  Neutral = 2,
  Friend = 3,
  Count = 4,
};

constexpr RelationTier relation_tier(int opinion) noexcept {
  if (opinion <= kEnemyOpinion) {
    return RelationTier::Enemy;
  }
  if (opinion <= kRivalOpinion) {
    return RelationTier::Rival;
  }
  if (opinion >= kFriendOpinion) {
    return RelationTier::Friend;
  }
  return RelationTier::Neutral;
}

// Стабильные имена для отладки/логов; порядок совпадает с RelationTier.
constexpr const char* relation_tier_name(RelationTier tier) noexcept {
  switch (tier) {
  case RelationTier::Enemy:
    return "enemy";
  case RelationTier::Rival:
    return "rival";
  case RelationTier::Neutral:
    return "neutral";
  case RelationTier::Friend:
    return "friend";
  case RelationTier::Count:
    break;
  }
  return "neutral";
}

// Ограниченная память событий: у сущности не больше kMaxMemoriesPerEntity
// записей. weight — сила воспоминания 0..100; tick — детерминированная метка
// события (передаёт вызывающая сторона, скрытых таймеров нет).
inline constexpr std::size_t kMaxMemoriesPerEntity = 8;
inline constexpr int kMaxMemoryWeight = 100;

struct RelationMemory {
  EntityId other = kNoEntity;
  std::int16_t weight = 0; // 0..100; 0 означает «забыто» и не хранится
  Tick tick = 0;
  SocialEvent event = SocialEvent::Talk;
};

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

  // remove() удаляет исходящее ребро a -> b (обратное не трогает). Память о b
  // при этом сохраняется: это история, а не активная связь.
  bool remove(EntityId a, EntityId b);

  // --- память событий ----------------------------------------------------
  // record_memory() добавляет/обновляет воспоминание a о `other`.
  //   * weight зажимается в 1..100; weight <= 0 — false, без изменений;
  //   * повторное событие с тем же `other` обновляет event/tick и берёт
  //     максимум веса (сильное воспоминание не стирается слабым);
  //   * при заполнении вытесняется самое слабое воспоминание, при равенстве —
  //     самое старое по tick, затем с меньшим индексом. Детерминированно.
  bool record_memory(EntityId a, EntityId other, SocialEvent event, Tick tick, int weight);

  std::size_t memory_count(EntityId a) const;
  std::size_t memory_entries() const noexcept; // суммарно по графу
  // Указатель на массив из memory_count(a) записей или nullptr. Валиден до
  // следующей мутации графа.
  const RelationMemory* memories(EntityId a) const;

  // Уменьшает вес каждого воспоминания на amount; обнулённые записи
  // удаляются компакцией с сохранением порядка. amount <= 0 — no-op.
  void decay_memory(int amount);

  // Уровень отношения a -> b из текущего opinion.
  RelationTier tier(EntityId a, EntityId b) const;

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
  // decay() уменьшает |opinion| каждого ребра на amount_per_day (не ниже 0);
  // знак сохраняется, флаги и сами рёбра остаются. Память событий при этом
  // остывает на memory_per_day и теряет обнулённые записи. memory_per_day <= 0
  // оставляет память как есть; amount_per_day <= 0 — полный no-op.
  void decay(int amount_per_day = kOpinionDecayPerDay, int memory_per_day = kMemoryDecayPerDay);
  // decay_days(days) — days последовательных дней старения; days <= 0 — no-op.
  void decay_days(int days, int amount_per_day = kOpinionDecayPerDay,
                  int memory_per_day = kMemoryDecayPerDay);

  // --- обслуживание ------------------------------------------------------
  void clear() noexcept;
  // Оценка owned-памяти (узлы + хеш-таблица), байты. Для тестов масштаба.
  std::size_t memory_bytes() const noexcept;

private:
  struct Node {
    RawEntity key = 0;
    std::uint8_t count = 0;
    std::uint8_t memory_count = 0;
    std::array<Relationship, kMaxEdgesPerEntity> edges{};
    std::array<RelationMemory, kMaxMemoriesPerEntity> memories{};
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
  // Общая часть record_memory: обновляет/вытесняет запись в уже найденном
  // узле, не разыскивая его повторно (горячий путь apply_social_event).
  bool store_memory(Node& node, EntityId other, SocialEvent event, Tick tick, int weight);
  void rehash(std::size_t capacity);
  void insert_slot(RawEntity key, std::uint32_t slot);

  std::vector<Node> nodes_;
  std::vector<std::uint32_t> table_; // открытая адресация: RawEntity -> slot
  std::size_t edge_count_ = 0;

  friend void tick_decay(RelationshipGraph& graph, Tick now, std::uint32_t forget_after);
  friend SocialEffect apply_social_event(RelationshipGraph& graph, EntityId a, EntityId b,
                                         SocialEvent event, int intensity);
};

// Применяет социальное событие к ребру actor -> target:
//   * мнение меняется на social_effect(event).opinion_delta * intensity и
//     зажимается в -100..100;
//   * при достижении порогов выставляются kFriend / kRival / kGrudge;
//   * clear_flags события (драка снимает kFriend) применяются сразу;
//   * reciprocal == true повторяет то же для target -> actor, false оставляет
//     связь односторонней;
//   * для каждого изменённого направления пишется воспоминание с весом
//     min(|delta|, 100) и переданным tick (по умолчанию 0).
// intensity <= 0, actor == target, kNoEntity — false без изменений.
// При нехватке места в графе возвращает false; уже записанное направление
// сохраняется (best-effort по направлениям, без откатов).
bool apply_social_event(RelationshipGraph& graph, SocialEvent event, EntityId actor,
                        EntityId target, int intensity = 1, bool reciprocal = true, Tick tick = 0);

// M30-REL-02: направленный вариант события a -> b (без reciprocal-флага).
//   * intensity зажимается в 0..100; 0 — no-op (возвращает нулевой эффект);
//   * мнение меняется на social_effect(event).opinion_delta * intensity и
//     зажимается в -100..100; ребро создаётся при отсутствии;
//   * clear_flags события применяются сразу, затем по порогам выставляются
//     kFriend / kRival / kGrudge;
//   * воспоминание о b пишется с меткой tick = 0; повторные события обновляют
//     существующую запись, а не плодят новые.
// Возвращает применённый эффект: opinion_delta уже умножен на intensity (до
// клампа мнения), clear_flags — маска снятых флагов. Если ребро создать нельзя
// (actor/target невалидны, self-edge, лимит 32 связи), возвращает нулевой
// SocialEffect и не меняет граф.
SocialEffect apply_social_event(RelationshipGraph& graph, EntityId a, EntityId b, SocialEvent event,
                                int intensity);

// M30-REL-02: тиковое старение, детерминированное по порядку хранения узлов.
//   * мнение каждого ребра тянется к 0 на kTickOpinionDecay (не переходя ноль);
//   * флаги kFriend / kRival / kGrudge снимаются, если текущее мнение вышло за
//     соответствующий порог; kLover старением не трогается;
//   * вес каждой памяти уменьшается на kTickMemoryDecay; обнулённые записи
//     удаляются, а запись старше forget_after (now - tick >= forget_after) и
//     слабая (вес <= kWeakMemoryWeight) забывается;
//   * рёбра и их количество не меняются. now <= memory.tick не считается
//     старением (защита от немонотонных часов).
void tick_decay(RelationshipGraph& graph, Tick now, std::uint32_t forget_after);

} // namespace nd
