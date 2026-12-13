#include "core.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace nd {

// T0.9 stub, переписан под контракт v0.1: границы проверяются, ошибка
// залипает в `failed`. Реальный формат и фрейминг модулей — M5 (ADR-0010).
void Archive::bytes(void* data, std::size_t size) {
  if (failed) {
    return;
  }
  if (writing) {
    if (data == nullptr && size != 0) {
      failed = true;
      return;
    }
    if (size == 0) {
      position = storage.size();
      return;
    }
    const std::size_t old_size = storage.size();
    storage.resize(old_size + size);
    std::memcpy(storage.data() + old_size, data, size);
    position = storage.size();
    return;
  }

  if (!bounds(size)) {
    failed = true;
    return;
  }
  if (size != 0) {
    std::memcpy(data, storage.data() + position, size);
  }
  position += size;
}

void Archive::string(std::string& value) {
  if (failed) {
    return;
  }
  auto length = static_cast<std::uint32_t>(writing ? value.size() : 0u);
  bytes(&length, sizeof(length));
  if (failed) {
    return;
  }
  if (writing) {
    if (length != 0) {
      bytes(value.data(), length);
    }
    return;
  }
  if (!bounds(length)) {
    failed = true;
    value.clear();
    return;
  }
  value.resize(length);
  if (length != 0) {
    bytes(value.data(), length);
  }
}

bool AccessSet::contains(std::uint32_t component) const noexcept {
  return std::find(components.begin(), components.end(), component) != components.end();
}

void register_core() {
  // Модуль пока без состояния; заглушки контрактов живут в подмодулях
  // core/rng, core/events, core/tasks.
}

} // namespace nd
