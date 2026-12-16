#pragma once

// ---------------------------------------------------------------------------
// src/sim/work/id_index.hpp — хеш-индексы для плотных массивов (M46-WORK-01).
//   * IdIndex     — uint32-ключ (JobId/EntityId) -> слот плотного массива;
//   * TargetIndex — 64-битный ключ (kind,target) -> JobId, O(1)-поиск дубля
//                   назначения без линейного скана по designations.
//
// Зона: src/sim/work/** (AGENTS.md §2). Контрактов не касается.
//
// Зачем отдельный заголовок: WorkSystem и HaulSystem держат плотные массивы
// записей (Designation/HaulJob, WorkerState) и ищут их по JobId/EntityId в
// каждом tick(). Раньше WorkSystem имел такую таблицу приватно, а HaulSystem
// искал линейно — на «N работ × M рабочих» это давало O(N·M) на тик и
// нарушало docs/PERFORMANCE.md §4/§10 (никаких std-хешей и O(n²) в горячем
// пути). Таблица вынесена в зону и используется обоими системами.
//
// Устройство (то же, что было в work_system.cpp, поведение не менялось):
//   * открытая адресация с линейным пробированием, ёмкость — степень двойки,
//     загрузка < 75%;
//   * удаление — tombstone; при перекосе могил таблица пересобирается в тот же
//     размер, иначе удваивается;
//   * ключи 0 и 0xFFFFFFFF — валидные JobId/EntityId, поэтому «пусто/могила»
//     различаются байтом состояния, а не sentinel-ключом;
//   * find/update/erase не аллоцируют (вызываются из tick), assign может
//     вырасти — он используется только на путях создания записи.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"

namespace nd {
namespace work {
namespace detail {

inline constexpr std::uint32_t kNoSlot = 0xFFFFFFFFu;
inline constexpr std::size_t kNoPosition = static_cast<std::size_t>(-1);

// Состояние ячейки: ключи 0 и 0xFFFFFFFF валидны, поэтому пустая и «мёртвая»
// ячейка — отдельные значения, а не sentinel-ключ.
inline constexpr std::uint8_t kSlotEmpty = 0;
inline constexpr std::uint8_t kSlotLive = 1;
inline constexpr std::uint8_t kSlotTombstone = 2;

// splitmix64-финализатор: id выдаются почти подряд, сырой id как хеш дал бы
// кластеризацию.
inline std::uint32_t mix_key(std::uint32_t key) noexcept {
  std::uint64_t x = static_cast<std::uint64_t>(key) + 0x9E3779B97F4A7C15ull;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
  return static_cast<std::uint32_t>(x ^ (x >> 31));
}

// EntityId (entt::entity) приводится к числовому значению: EnTT хранит version
// сам, а в индексе нужен стабильный 32-битный ключ.
inline std::uint32_t worker_key(EntityId id) noexcept {
  return static_cast<std::uint32_t>(id);
}

class IdIndex {
public:
  std::uint32_t find(std::uint32_t key) const noexcept {
    if (states_.empty()) {
      return kNoSlot;
    }
    const std::size_t mask = states_.size() - 1;
    std::size_t i = static_cast<std::size_t>(mix_key(key)) & mask;
    for (;;) {
      const std::uint8_t state = states_[i];
      if (state == kSlotEmpty) {
        return kNoSlot;
      }
      if (state == kSlotLive && keys_[i] == key) {
        return slots_[i];
      }
      i = (i + 1) & mask;
    }
  }

  // Вставляет ключ или обновляет слот существующего ключа.
  void assign(std::uint32_t key, std::uint32_t slot) {
    if (states_.empty()) {
      rehash(16);
    } else if ((live_ + dead_ + 1) * 4 >= states_.size() * 3) {
      // При большом числе могил пересобираемся в тот же размер: это дешевле
      // удвоения и снимает накопление tombstone.
      rehash(dead_ > live_ ? states_.size() : states_.size() * 2);
    }
    assign_current(key, slot);
  }

  // Обновляет слот заведомо существующего ключа без вставки и реаллокации:
  // нужен swap-remove внутри tick(), где аллокации недопустимы.
  void update(std::uint32_t key, std::uint32_t slot) noexcept {
    if (states_.empty()) {
      return;
    }
    const std::size_t mask = states_.size() - 1;
    std::size_t i = static_cast<std::size_t>(mix_key(key)) & mask;
    for (;;) {
      const std::uint8_t state = states_[i];
      if (state == kSlotEmpty) {
        return;
      }
      if (state == kSlotLive && keys_[i] == key) {
        slots_[i] = slot;
        return;
      }
      i = (i + 1) & mask;
    }
  }

  void erase(std::uint32_t key) noexcept {
    if (states_.empty()) {
      return;
    }
    const std::size_t mask = states_.size() - 1;
    std::size_t i = static_cast<std::size_t>(mix_key(key)) & mask;
    for (;;) {
      const std::uint8_t state = states_[i];
      if (state == kSlotEmpty) {
        return;
      }
      if (state == kSlotLive && keys_[i] == key) {
        states_[i] = kSlotTombstone;
        --live_;
        ++dead_;
        return;
      }
      i = (i + 1) & mask;
    }
  }

private:
  void assign_current(std::uint32_t key, std::uint32_t slot) noexcept {
    const std::size_t mask = states_.size() - 1;
    std::size_t i = static_cast<std::size_t>(mix_key(key)) & mask;
    std::size_t first_tombstone = kNoPosition;
    for (;;) {
      const std::uint8_t state = states_[i];
      if (state == kSlotLive && keys_[i] == key) {
        slots_[i] = slot;
        return;
      }
      if (state == kSlotTombstone) {
        if (first_tombstone == kNoPosition) {
          first_tombstone = i;
        }
      } else if (state == kSlotEmpty) {
        if (first_tombstone != kNoPosition) {
          i = first_tombstone;
          --dead_;
        }
        keys_[i] = key;
        slots_[i] = slot;
        states_[i] = kSlotLive;
        ++live_;
        return;
      }
      i = (i + 1) & mask;
    }
  }

  void rehash(std::size_t capacity) {
    std::vector<std::uint32_t> keys(capacity, 0);
    std::vector<std::uint32_t> slots(capacity, kNoSlot);
    std::vector<std::uint8_t> states(capacity, kSlotEmpty);
    const std::size_t mask = capacity - 1;
    for (std::size_t i = 0; i < states_.size(); ++i) {
      if (states_[i] != kSlotLive) {
        continue;
      }
      const std::uint32_t key = keys_[i];
      std::size_t j = static_cast<std::size_t>(mix_key(key)) & mask;
      while (states[j] != kSlotEmpty) {
        j = (j + 1) & mask;
      }
      keys[j] = key;
      slots[j] = slots_[i];
      states[j] = kSlotLive;
    }
    keys_.swap(keys);
    slots_.swap(slots);
    states_.swap(states);
    dead_ = 0;
  }

  std::vector<std::uint32_t> keys_;
  std::vector<std::uint32_t> slots_;
  std::vector<std::uint8_t> states_;
  std::size_t live_ = 0;
  std::size_t dead_ = 0;
};

// 64-bit -> uint32: индекс «одна работа на (kind, target)». Ключ — точное
// 64-битное значение (designation_key: 48 бит координат + вид), поэтому
// коллизии хешей не путают разные тайлы; значение — стабильный JobId, который
// не меняется при swap-remove плотного массива Designation.
inline std::uint64_t mix_key64(std::uint64_t key) noexcept {
  std::uint64_t x = key + 0x9E3779B97F4A7C15ull;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
  return x ^ (x >> 31);
}

class TargetIndex {
public:
  std::uint32_t find(std::uint64_t key) const noexcept {
    if (states_.empty()) {
      return kNoSlot;
    }
    const std::size_t mask = states_.size() - 1;
    std::size_t i = static_cast<std::size_t>(mix_key64(key)) & mask;
    for (;;) {
      const std::uint8_t state = states_[i];
      if (state == kSlotEmpty) {
        return kNoSlot;
      }
      if (state == kSlotLive && keys_[i] == key) {
        return slots_[i];
      }
      i = (i + 1) & mask;
    }
  }

  void assign(std::uint64_t key, std::uint32_t value) {
    if (states_.empty()) {
      rehash(16);
    } else if ((live_ + dead_ + 1) * 4 >= states_.size() * 3) {
      rehash(dead_ > live_ ? states_.size() : states_.size() * 2);
    }
    const std::size_t mask = states_.size() - 1;
    std::size_t i = static_cast<std::size_t>(mix_key64(key)) & mask;
    std::size_t first_tombstone = kNoPosition;
    for (;;) {
      const std::uint8_t state = states_[i];
      if (state == kSlotLive && keys_[i] == key) {
        slots_[i] = value;
        return;
      }
      if (state == kSlotTombstone) {
        if (first_tombstone == kNoPosition) {
          first_tombstone = i;
        }
      } else if (state == kSlotEmpty) {
        if (first_tombstone != kNoPosition) {
          i = first_tombstone;
          --dead_;
        }
        keys_[i] = key;
        slots_[i] = value;
        states_[i] = kSlotLive;
        ++live_;
        return;
      }
      i = (i + 1) & mask;
    }
  }

  void erase(std::uint64_t key) noexcept {
    if (states_.empty()) {
      return;
    }
    const std::size_t mask = states_.size() - 1;
    std::size_t i = static_cast<std::size_t>(mix_key64(key)) & mask;
    for (;;) {
      const std::uint8_t state = states_[i];
      if (state == kSlotEmpty) {
        return;
      }
      if (state == kSlotLive && keys_[i] == key) {
        states_[i] = kSlotTombstone;
        --live_;
        ++dead_;
        return;
      }
      i = (i + 1) & mask;
    }
  }

private:
  void rehash(std::size_t capacity) {
    std::vector<std::uint64_t> keys(capacity, 0);
    std::vector<std::uint32_t> slots(capacity, kNoSlot);
    std::vector<std::uint8_t> states(capacity, kSlotEmpty);
    const std::size_t mask = capacity - 1;
    for (std::size_t i = 0; i < states_.size(); ++i) {
      if (states_[i] != kSlotLive) {
        continue;
      }
      const std::uint64_t key = keys_[i];
      std::size_t j = static_cast<std::size_t>(mix_key64(key)) & mask;
      while (states[j] != kSlotEmpty) {
        j = (j + 1) & mask;
      }
      keys[j] = key;
      slots[j] = slots_[i];
      states[j] = kSlotLive;
    }
    keys_.swap(keys);
    slots_.swap(slots);
    states_.swap(states);
    dead_ = 0;
  }

  std::vector<std::uint64_t> keys_;
  std::vector<std::uint32_t> slots_;
  std::vector<std::uint8_t> states_;
  std::size_t live_ = 0;
  std::size_t dead_ = 0;
};

} // namespace detail
} // namespace work
} // namespace nd
