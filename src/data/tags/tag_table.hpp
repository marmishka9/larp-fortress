#pragma once

// ---------------------------------------------------------------------------
// src/data/tags/tag_table.hpp — интернирование строк тегов (M2-TAGS-01).
//
// Зона: src/data/tags/** (AGENTS.md §2). Тип TagId объявлен контрактом
// include/contracts/data.hpp (через core.hpp); сама таблица модульная и в
// контракт не добавляется.
//
// Модель:
//   * TagId 0 = «нет тега»; первый intern получает id 1;
//   * id выдаются в порядке первого интерна и не меняются до clear();
//   * intern идемпотентен: повторная строка возвращает тот же id;
//   * пустая строка и переполнение TagId -> kNoTag, таблица не меняется;
//   * finalize()/sorted_ids() дают канонический порядок по key (побайтово,
//     std::string::operator<), чтобы обход не зависел от порядка интерна.
//     Сами id при этом НЕ перенумеровываются: они остаются стабильными для
//     одного и того же входного порядка.
//
// Владение: таблица хранит собственные копии строк. name() возвращает
// borrowed-указатель, который переживает последующие intern() (std::deque не
// инвалидирует ссылки при push_back) и становится невалидным после clear().
// Потокобезопасность: нет; загрузчик работает в одном потоке.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <deque>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "contracts/core.hpp"

namespace nd::data {

class TagTable {
public:
  static constexpr TagId kNoTag = 0;

  // Возвращает стабильный id для `key`, при необходимости добавляя строку.
  // Пустая строка или исчерпание пространства TagId -> kNoTag.
  TagId intern(std::string_view key);

  // Borrowed имя тега или nullptr для kNoTag/неизвестного id.
  const std::string* name(TagId id) const noexcept;

  // Boundary-поиск без вставки. Пустая строка/неизвестный key -> kNoTag.
  TagId find(std::string_view key) const noexcept;

  std::size_t size() const noexcept {
    return names_.size();
  }

  void clear() noexcept;

  // Строит кэш канонического порядка заранее (необязательно: sorted_ids()
  // делает это лениво). Идемпотентен; новый intern() сбрасывает кэш.
  void finalize();

  // Id в порядке возрастания key. Вектор принадлежит таблице и валиден до
  // следующего intern()/clear().
  const std::vector<TagId>& sorted_ids() const;

private:
  // Heterogeneous lookup: find(std::string_view) не аллоцирует временную
  // строку и остаётся noexcept.
  struct StringHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view value) const noexcept {
      return std::hash<std::string_view>{}(value);
    }
  };

  struct StringEqual {
    using is_transparent = void;
    bool operator()(std::string_view lhs, std::string_view rhs) const noexcept {
      return lhs == rhs;
    }
  };

  void ensure_sorted() const;

  std::deque<std::string> names_; // индекс = id - 1, порядок первого интерна
  std::unordered_map<std::string, TagId, StringHash, StringEqual> ids_;
  mutable std::vector<TagId> sorted_;
  mutable bool sorted_ready_ = false;
};

} // namespace nd::data
