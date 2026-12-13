#include "tag_index.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace nd::data {

namespace {

const std::vector<TagId> kEmptyTags;
const std::vector<TagIndex::OwnerId> kEmptyOwners;

} // namespace

TagIndex::TagIndex(std::size_t owner_capacity) {
  reserve_owners(owner_capacity);
}

void TagIndex::reserve_owners(std::size_t count) {
  if (count > owners_.size()) {
    owners_.resize(count);
  }
}

void TagIndex::reserve_tags(std::size_t count) {
  if (count > by_tag_.size()) {
    by_tag_.resize(count);
  }
}

TagIndex::Entry& TagIndex::owner_entry(OwnerId owner) {
  if (owner >= owners_.size()) {
    owners_.resize(static_cast<std::size_t>(owner) + 1);
  }
  return owners_[owner];
}

void TagIndex::ensure_tag_slot(TagId tag) {
  if (tag >= by_tag_.size()) {
    by_tag_.resize(static_cast<std::size_t>(tag) + 1);
  }
}

void TagIndex::link_tag(TagId tag, OwnerId owner) {
  ensure_tag_slot(tag);
  std::vector<OwnerId>& owners = by_tag_[tag];
  const bool was_empty = owners.empty();
  const auto at = std::lower_bound(owners.begin(), owners.end(), owner);
  if (at == owners.end() || *at != owner) {
    owners.insert(at, owner);
    if (was_empty) {
      ++tag_count_;
    }
  }
}

void TagIndex::unlink_tag(TagId tag, OwnerId owner) noexcept {
  if (tag >= by_tag_.size()) {
    return;
  }
  std::vector<OwnerId>& owners = by_tag_[tag];
  const auto at = std::lower_bound(owners.begin(), owners.end(), owner);
  if (at == owners.end() || *at != owner) {
    return;
  }
  owners.erase(at);
  if (owners.empty()) {
    --tag_count_;
  }
}

bool TagIndex::add_tag(OwnerId owner, TagId tag) {
  if (owner == kNoOwner || tag == kNoTag) {
    return false;
  }

  Entry& entry = owner_entry(owner);
  if (std::find(entry.tags.begin(), entry.tags.end(), tag) != entry.tags.end()) {
    return false;
  }

  const bool was_empty = entry.tags.empty();
  entry.tags.push_back(tag);
  if (tag < kMaskBits) {
    entry.low_mask |= Mask{1} << tag;
  }
  link_tag(tag, owner);
  if (was_empty) {
    ++owner_count_;
  }
  return true;
}

bool TagIndex::remove_tag(OwnerId owner, TagId tag) {
  if (owner == kNoOwner || tag == kNoTag || owner >= owners_.size()) {
    return false;
  }

  Entry& entry = owners_[owner];
  const auto at = std::find(entry.tags.begin(), entry.tags.end(), tag);
  if (at == entry.tags.end()) {
    return false;
  }

  entry.tags.erase(at);
  if (tag < kMaskBits) {
    entry.low_mask &= ~(Mask{1} << tag);
  }
  unlink_tag(tag, owner);
  if (entry.tags.empty()) {
    --owner_count_;
  }
  return true;
}

void TagIndex::set_tags(OwnerId owner, std::span<const TagId> tags) {
  if (owner == kNoOwner) {
    return;
  }

  Entry& entry = owner_entry(owner);
  std::vector<TagId> desired;
  desired.reserve(tags.size());
  for (const TagId tag : tags) {
    if (tag == kNoTag) {
      continue;
    }
    if (std::find(desired.begin(), desired.end(), tag) == desired.end()) {
      desired.push_back(tag);
    }
  }

  // Снимок старого набора: remove_tag/add_tag меняют entry.tags.
  const std::vector<TagId> current = entry.tags;
  for (const TagId tag : current) {
    if (std::find(desired.begin(), desired.end(), tag) == desired.end()) {
      remove_tag(owner, tag);
    }
  }
  for (const TagId tag : desired) {
    add_tag(owner, tag);
  }
}

void TagIndex::clear_owner(OwnerId owner) {
  if (owner == kNoOwner || owner >= owners_.size()) {
    return;
  }

  Entry& entry = owners_[owner];
  if (entry.tags.empty()) {
    entry.low_mask = 0;
    return;
  }

  std::vector<TagId> old;
  old.swap(entry.tags);
  entry.low_mask = 0;
  --owner_count_;
  for (const TagId tag : old) {
    unlink_tag(tag, owner);
  }
}

void TagIndex::clear() noexcept {
  owners_.clear();
  by_tag_.clear();
  owner_count_ = 0;
  tag_count_ = 0;
}

const std::vector<TagId>& TagIndex::tags(OwnerId owner) const noexcept {
  if (owner == kNoOwner || owner >= owners_.size()) {
    return kEmptyTags;
  }
  return owners_[owner].tags;
}

bool TagIndex::has_tag(OwnerId owner, TagId tag) const noexcept {
  if (owner == kNoOwner || tag == kNoTag || owner >= owners_.size()) {
    return false;
  }
  const Entry& entry = owners_[owner];
  if (tag < kMaskBits) {
    return (entry.low_mask & (Mask{1} << tag)) != 0;
  }
  return std::find(entry.tags.begin(), entry.tags.end(), tag) != entry.tags.end();
}

TagIndex::Mask TagIndex::mask(OwnerId owner) const noexcept {
  if (owner == kNoOwner || owner >= owners_.size()) {
    return 0;
  }
  return owners_[owner].low_mask;
}

bool TagIndex::matches(OwnerId owner, Mask mask) const noexcept {
  if (owner == kNoOwner || mask == 0 || owner >= owners_.size()) {
    return false;
  }
  return (owners_[owner].low_mask & mask) != 0;
}

const std::vector<TagIndex::OwnerId>& TagIndex::owners_with_tag(TagId tag) const noexcept {
  if (tag == kNoTag || tag >= by_tag_.size()) {
    return kEmptyOwners;
  }
  return by_tag_[tag];
}

void TagIndex::query_mask(Mask mask, std::vector<OwnerId>& out) const {
  out.clear();
  if (mask == 0) {
    return;
  }

  // Частный случай «один тег»: список уже отсортирован и без дубликатов,
  // сортировка объединения не нужна.
  if ((mask & (mask - 1)) == 0) {
    // Бит 0 соответствует TagId 0 («нет тега») и игнорируется.
    for (TagId tag = 1; tag < kMaskBits; ++tag) {
      if ((mask & (Mask{1} << tag)) != 0) {
        const std::vector<OwnerId>& owners = owners_with_tag(tag);
        out.assign(owners.begin(), owners.end());
        return;
      }
    }
    return;
  }

  for (TagId tag = 1; tag < kMaskBits; ++tag) {
    if ((mask & (Mask{1} << tag)) == 0) {
      continue;
    }
    const std::vector<OwnerId>& owners = owners_with_tag(tag);
    out.insert(out.end(), owners.begin(), owners.end());
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
}

std::vector<TagIndex::OwnerId> TagIndex::query_mask(Mask mask) const {
  std::vector<OwnerId> out;
  query_mask(mask, out);
  return out;
}

} // namespace nd::data
