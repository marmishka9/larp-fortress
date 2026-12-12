#include "tag_table.hpp"

#include <algorithm>
#include <limits>

namespace nd::data {

TagId TagTable::intern(std::string_view key) {
  if (key.empty()) {
    return kNoTag;
  }

  const auto found = ids_.find(key);
  if (found != ids_.end()) {
    return found->second;
  }

  if (names_.size() >= static_cast<std::size_t>(std::numeric_limits<TagId>::max())) {
    return kNoTag;
  }

  const TagId id = static_cast<TagId>(names_.size() + 1);
  names_.emplace_back(key);
  ids_.emplace(std::string(key), id);
  sorted_ready_ = false;
  return id;
}

const std::string* TagTable::name(TagId id) const noexcept {
  if (id == kNoTag) {
    return nullptr;
  }
  const std::size_t index = static_cast<std::size_t>(id) - 1;
  if (index >= names_.size()) {
    return nullptr;
  }
  return &names_[index];
}

TagId TagTable::find(std::string_view key) const noexcept {
  if (key.empty()) {
    return kNoTag;
  }
  const auto found = ids_.find(key);
  return found == ids_.end() ? kNoTag : found->second;
}

void TagTable::clear() noexcept {
  names_.clear();
  ids_.clear();
  sorted_.clear();
  sorted_ready_ = false;
}

void TagTable::finalize() {
  ensure_sorted();
}

const std::vector<TagId>& TagTable::sorted_ids() const {
  ensure_sorted();
  return sorted_;
}

void TagTable::ensure_sorted() const {
  if (sorted_ready_) {
    return;
  }

  sorted_.resize(names_.size());
  for (std::size_t i = 0; i < names_.size(); ++i) {
    sorted_[i] = static_cast<TagId>(i + 1);
  }

  // Ключи уникальны, поэтому порядок строгий и не зависит от порядка интерна.
  std::sort(sorted_.begin(), sorted_.end(),
            [this](TagId lhs, TagId rhs) { return names_[lhs - 1] < names_[rhs - 1]; });
  sorted_ready_ = true;
}

} // namespace nd::data
