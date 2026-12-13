#pragma once

// ---------------------------------------------------------------------------
// src/core/rng/rng_streams.hpp — независимые потоки RNG (задача M1-RNG-02).
//
// Контрактный nd::Rng (include/contracts/core.hpp) — один PCG32-поток. Игре
// нужны несвязанные потоки на подсистемы: мир, бой, AI и события. Этот
// заголовок добавляет RngStreams — владельца четырёх nd::Rng, выведенных из
// одного корневого сида через фиксированные фазы split_rng(), плюс снимок и
// сериализацию состояния для детерминированного replay.
//
// Гарантии:
//   * вытягивание из одного потока не меняет состояние остальных;
//   * одинаковый root_seed даёт одинаковые последовательности на всех
//     платформах (PCG32 + splitmix64, фиксированные константы);
//   * состояние сериализуется в Archive и восстанавливается, после чего
//     поток продолжается ровно так же, как без сохранения/загрузки.
//
// Фазы потоков — часть формата replay: kRngStreamPhaseBase и порядок
// RngStreamId нельзя менять без новой версии kRngStreamsFormatVersion.
//
// Зона: src/core/rng/** (AGENTS.md §2).
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>

#include "contracts/core.hpp"
#include "rng.hpp"

namespace nd {

// Идентификаторы потоков. Значение входит в сид через фазу, поэтому порядок
// фиксирован; новые потоки добавляются только в конец (с увеличением
// kRngStreamCount и версии формата), существующие не перенумеровываются.
enum class RngStreamId : std::uint8_t {
  World = 0,  // генерация/эволюция мира, погода, события региона
  Combat = 1, // попадания, урон, разброс
  Ai = 2,     // выбор целей/действий, планирование
  Events = 3, // случайные события, лут, слухи
  Count = 4,  // не поток: размер массива
};

inline constexpr std::size_t kRngStreamCount = 4;

// Версия payload'а RngStreams::write/read. Меняется при изменении состава
// сохраняемых полей; читатель другой версии отвергает блок.
inline constexpr std::uint32_t kRngStreamsFormatVersion = 1;

// База фаз потоков. Высокая и «магическая», чтобы не пересечься с фазами
// сущностей/систем (0, 1, 2, ... и phase+1 в golden-сценариях): у одной пары
// (root_seed, phase) должен быть один поток.
inline constexpr std::uint64_t kRngStreamPhaseBase = 0x53545245414D0000ull; // "STREAM"

static_assert(static_cast<std::size_t>(RngStreamId::Count) == kRngStreamCount,
              "kRngStreamCount must match RngStreamId::Count");

constexpr std::size_t rng_stream_index(RngStreamId id) noexcept {
  return static_cast<std::size_t>(id);
}

constexpr bool is_valid_rng_stream(RngStreamId id) noexcept {
  return rng_stream_index(id) < kRngStreamCount;
}

// Список всех потоков в фиксированном порядке — для итерации без приведения
// enum к числу в вызывающем коде.
inline constexpr std::array<RngStreamId, kRngStreamCount> kRngStreamIds{
    RngStreamId::World, RngStreamId::Combat, RngStreamId::Ai, RngStreamId::Events};

// Набор независимых потоков. Value type: копия продолжает собственную
// последовательность и не влияет на оригинал (как и nd::Rng).
// Не потокобезопасен: у каждой системы/потока свой RngStreams.
class RngStreams {
public:
  // Полное состояние набора: корневой сид и состояние каждого потока.
  // Trivially copyable — годится для быстрых снимков в памяти.
  struct Snapshot {
    std::uint64_t root_seed = 0;
    std::array<std::uint64_t, kRngStreamCount> states{};
  };

  // Корневой сид 0; все потоки детерминированно инициализированы.
  RngStreams() noexcept;

  explicit RngStreams(std::uint64_t root_seed) noexcept;

  // Пересидировать все потоки от нового корня. Уже вытянутые значения не
  // откатываются: это явный сброс, а не replay.
  void reseed(std::uint64_t root_seed) noexcept;

  std::uint64_t root_seed() const noexcept {
    return root_seed_;
  }

  // Поток по идентификатору. id должен быть < RngStreamId::Count; Count —
  // не поток, и передавать его нельзя.
  Rng& stream(RngStreamId id) noexcept {
    return streams_[rng_stream_index(id)];
  }
  const Rng& stream(RngStreamId id) const noexcept {
    return streams_[rng_stream_index(id)];
  }

  Rng& world() noexcept {
    return stream(RngStreamId::World);
  }
  Rng& combat() noexcept {
    return stream(RngStreamId::Combat);
  }
  Rng& ai() noexcept {
    return stream(RngStreamId::Ai);
  }
  Rng& events() noexcept {
    return stream(RngStreamId::Events);
  }

  // Детерминированная функция вывода потока из корня. Вынесена наружу, чтобы
  // тесты и инструменты могли воспроизвести поток без объекта RngStreams.
  static Rng make_stream(std::uint64_t root_seed, RngStreamId id) noexcept;

  Snapshot snapshot() const noexcept;
  void restore(const Snapshot& snapshot) noexcept;

  // Пишет payload в Archive: endian-тег, версия, корневой сид, состояния.
  // При неверном режиме архива выставляет failed и ничего не пишет.
  void write(Archive& out) const;

  // Читает payload, проверяя тег/версию/границы. При ошибке состояние набора
  // не меняется, в архив выставляется failed, возвращается false.
  bool read(Archive& in);

private:
  std::uint64_t root_seed_ = 0;
  std::array<Rng, kRngStreamCount> streams_{};
};

} // namespace nd
