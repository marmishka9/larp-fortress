#pragma once

// ---------------------------------------------------------------------------
// src/data/tags/tag_index.hpp — индекс тегов для запросов по маске/категории
// (M2-TAGS-02).
//
// Зона: src/data/tags/** (AGENTS.md §2). TagTable (M2-TAGS-01) остаётся без
// изменений: индекс — отдельный слой поверх уже выданных TagId.
//
// Модель:
//   * у записи (owner) есть набор тегов; owner — неотрицательный целочисленный
//     id, 0 зарезервирован как «нет записи». Для дефов это DefId своего
//     namespace, поэтому индекс обычно один на DefKind;
//   * индекс держит обе стороны (owner -> tags и tag -> owners), поэтому
//     обновление одного тега не требует полного перестроения;
//   * запрос по маске — 64-битная маска, где бит N соответствует TagId N
//     (как Inserter::tag_mask/Route::tag_mask в contracts/industry.hpp).
//     Теги >= 64 в маску не входят, но остаются доступны по id/категории;
//   * mask == 0 не значит «любой»: индекс отвечает false/пусто, решение
//     «0 = без фильтра» остаётся за вызывающим (так же работают belts);
//   * списки owners_with_tag отсортированы по возрастанию owner, чтобы обход
//     был детерминированным независимо от порядка обновлений.
//
// Владение: индекс хранит собственные копии TagId. tags()/owners_with_tag()
// возвращают borrowed-ссылки, валидные до следующего изменения индекса или
// clear(). Потокобезопасность: нет; загрузка/валидация идут в одном потоке.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <vector>

#include "contracts/core.hpp"

namespace nd::data {

class TagIndex {
public:
  using OwnerId = std::uint32_t;
  using Mask = std::uint64_t;

  static constexpr OwnerId kNoOwner = 0;
  static constexpr TagId kNoTag = 0;
  static constexpr std::size_t kMaskBits = 64;

  TagIndex() = default;
  explicit TagIndex(std::size_t owner_capacity);

  // Резерв под owner/tag пространства. Не меняет содержимое и счётчики.
  void reserve_owners(std::size_t count);
  void reserve_tags(std::size_t count);

  // Заменяет набор тегов owner. Дубликаты и kNoTag игнорируются, owner == 0
  // не индексируется. Старые связи удаляются, новые добавляются.
  void set_tags(OwnerId owner, std::span<const TagId> tags);
  void set_tags(OwnerId owner, std::initializer_list<TagId> tags) {
    set_tags(owner, std::span<const TagId>(tags.begin(), tags.size()));
  }

  // Добавить/удалить один тег. false — no-op (owner/tag == 0, тег уже есть
  // или его нет).
  bool add_tag(OwnerId owner, TagId tag);
  bool remove_tag(OwnerId owner, TagId tag);

  // Убрать все теги owner (owner остаётся валидным пустым слотом).
  void clear_owner(OwnerId owner);
  void clear() noexcept;

  [[nodiscard]] std::size_t owner_count() const noexcept {
    return owner_count_;
  }
  [[nodiscard]] std::size_t tag_count() const noexcept {
    return tag_count_;
  }
  [[nodiscard]] bool empty() const noexcept {
    return owner_count_ == 0;
  }

  // Borrowed теги owner (порядок — порядок вставки). Пустой вектор для
  // невалидного/пустого owner.
  [[nodiscard]] const std::vector<TagId>& tags(OwnerId owner) const noexcept;

  [[nodiscard]] bool has_tag(OwnerId owner, TagId tag) const noexcept;

  // Битовая маска тегов owner (только TagId < 64). mask == 0 — низких тегов
  // нет.
  [[nodiscard]] Mask mask(OwnerId owner) const noexcept;

  // true, если у owner есть хотя бы один тег, чей бит установлен в mask.
  // Учитываются только TagId < 64; mask == 0 -> false. Горячий предикат для
  // belts::TagMatcher: O(1) по предвычисленной маске owner.
  [[nodiscard]] bool matches(OwnerId owner, Mask mask) const noexcept;

  // Borrowed отсортированный список owners с тегом. Пустой для неизвестного
  // тега/kNoTag.
  [[nodiscard]] const std::vector<OwnerId>& owners_with_tag(TagId tag) const noexcept;

  // Очищает out и складывает по разу каждый owner, у которого есть тег из
  // mask, по возрастанию owner. mask == 0 -> пусто.
  void query_mask(Mask mask, std::vector<OwnerId>& out) const;
  [[nodiscard]] std::vector<OwnerId> query_mask(Mask mask) const;

private:
  struct Entry {
    std::vector<TagId> tags; // без дубликатов, в порядке вставки
    Mask low_mask = 0;       // биты для TagId 1..63
  };

  Entry& owner_entry(OwnerId owner);
  void ensure_tag_slot(TagId tag);
  void link_tag(TagId tag, OwnerId owner);
  void unlink_tag(TagId tag, OwnerId owner) noexcept;

  std::vector<Entry> owners_;                // индекс = owner; слот 0 не используется
  std::vector<std::vector<OwnerId>> by_tag_; // индекс = TagId; слот 0 не используется
  std::size_t owner_count_ = 0;              // owners с непустым набором тегов
  std::size_t tag_count_ = 0;                // непустых by_tag_ слотов
};

// 64-битная маска из набора TagId (бит N = тег N, только N < 64).
[[nodiscard]] constexpr TagIndex::Mask make_tag_mask(std::span<const TagId> tags) noexcept {
  TagIndex::Mask mask = 0;
  for (std::size_t i = 0; i < tags.size(); ++i) {
    const TagId tag = tags[i];
    if (tag != TagIndex::kNoTag && tag < TagIndex::kMaskBits) {
      mask |= TagIndex::Mask{1} << tag;
    }
  }
  return mask;
}

[[nodiscard]] constexpr bool tag_mask_contains(TagIndex::Mask mask, TagId tag) noexcept {
  return tag != TagIndex::kNoTag && tag < TagIndex::kMaskBits &&
         ((mask >> tag) & TagIndex::Mask{1}) != 0;
}

} // namespace nd::data
