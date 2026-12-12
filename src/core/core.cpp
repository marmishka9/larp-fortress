#include "core.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace nd {

// --- Archive ---------------------------------------------------------------
// Заглушка T0.9: наивный последовательный формат без выравнивания и без
// проверки версии. Чтение не выходит за границы буфера и не падает.
// TODO(save): версионирование и строгая проверка границ на уровне save.

void Archive::bytes(void* data, std::size_t size) {
  if (data == nullptr || size == 0) {
    return;
  }
  if (writing) {
    auto* first = static_cast<std::byte*>(data);
    storage.insert(storage.end(), first, first + size);
    position = storage.size();
    return;
  }
  if (position >= storage.size()) {
    // Буфер исчерпан: оставляем приёмник как есть, курсор не двигаем.
    return;
  }
  const std::size_t available = storage.size() - position;
  const std::size_t count = std::min(size, available);
  std::memcpy(data, storage.data() + position, count);
  position += count;
}

void Archive::string(std::string& value) {
  auto length = static_cast<std::uint32_t>(writing ? value.size() : 0u);
  bytes(&length, sizeof(length));
  if (writing) {
    if (length != 0) {
      bytes(value.data(), length);
    }
    return;
  }
  const std::size_t remaining = storage.size() - std::min(position, storage.size());
  if (static_cast<std::size_t>(length) > remaining) {
    value.clear();
    return;
  }
  value.resize(length);
  if (length != 0) {
    bytes(value.data(), length);
  }
}

// --- AccessSet -------------------------------------------------------------

bool AccessSet::contains(std::uint32_t component) const noexcept {
  return std::find(components.begin(), components.end(), component) != components.end();
}

void register_core() {
  // Модуль пока без состояния; заглушки контрактов живут в подмодулях
  // core/rng, core/events, core/tasks.
}

} // namespace nd
